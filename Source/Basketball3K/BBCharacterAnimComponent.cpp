#include "BBCharacterAnimComponent.h"

#include "Animation/AnimSequence.h"
#include "BBAnimInstance.h"
#include "BBBall.h"
#include "BBMoveSet.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"

UBBCharacterAnimComponent::UBBCharacterAnimComponent()
{
	PrimaryComponentTick.bCanEverTick = false; // driven by the owner, see the class comment
}

bool UBBCharacterAnimComponent::Setup(USkeletalMeshComponent* InBody, const UBBMoveSet* InMoveSet)
{
	Body = InBody;
	MoveSet = InMoveSet;
	bSkeletal = bMocap = false;
	if (!Body || !MoveSet)
	{
		return false;
	}

	USkeletalMesh* Mesh = MoveSet->Mesh.LoadSynchronous();
	AnimIdle = MoveSet->Idle.LoadSynchronous();
	AnimJog = { MoveSet->JogFwd.LoadSynchronous(), MoveSet->JogBwd.LoadSynchronous(),
		MoveSet->JogLeft.LoadSynchronous(), MoveSet->JogRight.LoadSynchronous() };
	if (!Mesh || !AnimIdle)
	{
		UE_LOG(LogTemp, Warning, TEXT("[Basketball3K] Mannequin not found (%s), using the primitive figure"), *MoveSet->Mesh.ToString());
		return false;
	}

	Body->SetSkeletalMesh(Mesh);
	Body->SetAnimInstanceClass(UBBAnimInstance::StaticClass());
	Body->SetVisibility(true);
	bSkeletal = true;
	UE_LOG(LogTemp, Log, TEXT("[Basketball3K] Using the skeletal mannequin"));
	SetupMocap();
	return true;
}

void UBBCharacterAnimComponent::SetupMocap()
{
	McDribble = MoveSet->Dribble.LoadSynchronous();
	McShot = MoveSet->Shot.LoadSynchronous();
	if (!McDribble || !McShot)
	{
		UE_LOG(LogTemp, Warning, TEXT("[Basketball3K] Mocap clips not found (%s, %s; run Tools/unreal/retarget_mocap.py), using procedural arms"),
			*MoveSet->Dribble.ToString(), *MoveSet->Shot.ToString());
		return;
	}
	DribbleFix = BBClip::ComputeClipFix(McDribble, 0.f, McDribble->GetPlayLength());
	DribbleContacts = BBClip::FindContacts(McDribble);
	McShotRelease = BBClip::FindShotRelease(McShot);
	McShotStart = FMath::Max(0.f, McShotRelease - MoveSet->ShotLeadIn);
	ShotFix = BBClip::ComputeClipFix(McShot, McShotStart, McShotRelease);
	if (UBBAnimInstance* AI = GetAnim())
	{
		AI->SetClipFix(McDribble, DribbleFix);
		AI->SetClipFix(McShot, ShotFix);
	}
	UE_LOG(LogTemp, Log, TEXT("[Basketball3K] Clip fixes: dribble yaw %.0f off (%.0f, %.0f), shot yaw %.0f off (%.0f, %.0f)"),
		DribbleFix.Rotator().Yaw, DribbleFix.GetTranslation().X, DribbleFix.GetTranslation().Y,
		ShotFix.Rotator().Yaw, ShotFix.GetTranslation().X, ShotFix.GetTranslation().Y);
	bMocap = DribbleContacts.Num() > 0;

	UE_LOG(LogTemp, Log, TEXT("[Basketball3K] Mocap dribble %s: %.2fs, %d contacts"), *McDribble->GetName(), McDribble->GetPlayLength(), DribbleContacts.Num());
	for (const FBBContact& C : DribbleContacts)
	{
		UE_LOG(LogTemp, Log, TEXT("[Basketball3K]   contact %s %.2f -> %.2f"), C.Hand ? TEXT("R") : TEXT("L"), C.Start, C.End);
	}
	UE_LOG(LogTemp, Log, TEXT("[Basketball3K] Mocap shot %s: %.2fs, release at %.2fs, played from %.2fs"), *McShot->GetName(), McShot->GetPlayLength(), McShotRelease, McShotStart);
	if (!bMocap)
	{
		UE_LOG(LogTemp, Warning, TEXT("[Basketball3K] No hand contacts found in the dribble clip, using procedural arms"));
	}
}

UBBAnimInstance* UBBCharacterAnimComponent::GetAnim() const
{
	return Body ? Cast<UBBAnimInstance>(Body->GetAnimInstance()) : nullptr;
}

void UBBCharacterAnimComponent::UpdateBody(float Dt, const FBBAnimFrameInput& In, const FVector (&WristLocal)[2], const FVector (&ElbowLocal)[2])
{
	UBBAnimInstance* AI = bSkeletal ? GetAnim() : nullptr;
	if (!AI)
	{
		return;
	}

	// Body goes up with the jump; legs/torso come from the animations
	Body->SetRelativeLocation(FVector(0.f, 0.f, bMocap ? 0.f : In.JumpLift)); // mocap clips jump by themselves

	// Locomotion: idle <-> jog in the dominant direction, play rate matched to the speed
	const FVector& LocalVel = In.LocalVelocity;
	const float JogSpeed = FMath::Max(MoveSet->JogAnimSpeed, 1.f);
	const float Speed = LocalVel.Size2D();
	const float K = FMath::Clamp(Speed / FMath::Max(JogSpeed * 0.6f, 1.f), 0.f, 1.f);
	int32 Dir = 0;
	if (FMath::Abs(LocalVel.X) >= FMath::Abs(LocalVel.Y))
	{
		Dir = LocalVel.X >= 0.f ? 0 : 1;
	}
	else
	{
		Dir = LocalVel.Y < 0.f ? 2 : 3;
	}
	UAnimSequence* Jog = AnimJog.IsValidIndex(Dir) ? AnimJog[Dir].Get() : nullptr;
	const float Rate = Speed > 10.f ? FMath::Clamp(Speed / JogSpeed, 0.6f, 1.5f) : 1.f;
	// Mocap drives the whole body; legs blend from the dribble clip into the jog when moving
	UAnimSequence* Stand = (bMocap && In.bBallHeld) ? McDribble.Get() : AnimIdle.Get();
	AI->SetBase(Stand, Jog, Jog ? K : 0.f, Rate);

	// Arms: IK to the procedural hands (ball handling) while we have the ball or shoot (not needed with mocap)
	const float Target = (!bMocap && (In.bBallHeld || In.bShooting)) ? 1.f : 0.f;
	ArmIKAlpha = FMath::FInterpTo(ArmIKAlpha, Target, Dt, 8.f);
	if (ArmIKAlpha < 0.001f)
	{
		ArmIKAlpha = 0.f;
	}
	const FTransform ToCS = Body->GetRelativeTransform();
	AI->SetArmIK(ArmIKAlpha,
		ToCS.InverseTransformPosition(WristLocal[0]), ToCS.InverseTransformPosition(ElbowLocal[0]),
		ToCS.InverseTransformPosition(WristLocal[1]), ToCS.InverseTransformPosition(ElbowLocal[1]));
}

bool UBBCharacterAnimComponent::PlayShot(float& OutReleaseAt, float& OutEndAt)
{
	UBBAnimInstance* AI = bMocap ? GetAnim() : nullptr;
	if (!AI)
	{
		return false;
	}
	AI->PlayAction(McShot, MoveSet->ShotBlendIn, MoveSet->ShotBlendOut, 1.f, McShotStart);
	OutReleaseAt = McShotRelease - McShotStart;
	OutEndAt = FMath::Min(McShot->GetPlayLength() - McShotStart, OutReleaseAt + MoveSet->ShotFollowThrough);
	return true;
}

void UBBCharacterAnimComponent::StopShot()
{
	if (UBBAnimInstance* AI = bMocap ? GetAnim() : nullptr)
	{
		AI->StopAction(MoveSet->ShotBlendOut);
	}
}

FVector UBBCharacterAnimComponent::PalmWorld(int32 Hand) const
{
	for (const TCHAR* N : BBClip::PalmBoneNames[Hand])
	{
		if (Body->GetBoneIndex(FName(N)) != INDEX_NONE)
		{
			return Body->GetBoneLocation(FName(N));
		}
	}
	return Body->GetComponentLocation() + FVector(0.f, 0.f, 100.f);
}

FVector UBBCharacterAnimComponent::ShotHoldBallWorld() const
{
	// Two hands on the sides of the ball -> between the palms; shooting hand under the ball -> above the right palm
	const FVector L = PalmWorld(0), Rp = PalmWorld(1);
	const float R = BBBallDims::Radius;
	const float Apart = FMath::SmoothStep(2.f * R + 6.f, 2.f * R + 22.f, float(FVector::Dist(L, Rp)));
	return FMath::Lerp((L + Rp) * 0.5f, Rp + FVector(0.f, 0.f, R + 2.f), Apart);
}

void UBBCharacterAnimComponent::UpdateBall(float Dt, ABBBall* Ball, const FBBAnimFrameInput& In, float FloorZ)
{
	UBBAnimInstance* AI = bMocap ? GetAnim() : nullptr;
	if (!AI || !Ball)
	{
		return;
	}

	// Dribble clip runs a bit faster when running; its time drives both the upper body and the ball
	const float K = FMath::Clamp(float(In.LocalVelocity.Size2D()) / FMath::Max(In.MaxMoveSpeed, 1.f), 0.f, 1.f);
	const float Len = McDribble->GetPlayLength();
	DribbleClipTime = FMath::Fmod(DribbleClipTime + Dt * FMath::Lerp(1.f, MoveSet->DribbleRateAtRun, K), Len);
	AI->SetUpper(McDribble, DribbleClipTime, In.bDribbling ? 1.f : 0.f);

	if (!In.bBallHeld)
	{
		bPrevHeld = false;
		bHaveContactBall = false;
		return;
	}

	if (!bPrevHeld)
	{
		// Ball comes back into the hands (after a shot): blend from where it is
		BallFromWorld = Ball->GetActorLocation();
		BallFromAlpha = 0.f;
	}
	bPrevHeld = true;

	const float R = BBBallDims::Radius;
	const FVector Down(0.f, 0.f, R + 2.5f);
	FVector Target;
	if (In.bShooting)
	{
		if (bHaveContactBall)
		{
			// Gather: blend from the dribble into the shooting hold
			BallFromWorld = Ball->GetActorLocation();
			BallFromAlpha = 0.f;
			bHaveContactBall = false;
		}
		Target = ShotHoldBallWorld();
	}
	else
	{
		const float T = DribbleClipTime;
		const FBBContact* InHand = nullptr;
		for (const FBBContact& C : DribbleContacts)
		{
			if (T >= C.Start && T <= C.End) { InHand = &C; break; }
		}
		if (InHand)
		{
			Target = PalmWorld(InHand->Hand) - Down;
			LastContactBall = Target;
			bHaveContactBall = true;
		}
		else
		{
			// Previous release and next catch (wrapping around the loop)
			const FBBContact* Prev = &DribbleContacts.Last();
			float PrevEnd = Prev->End - Len;
			const FBBContact* Next = &DribbleContacts[0];
			float NextStart = Next->Start + Len;
			for (const FBBContact& C : DribbleContacts)
			{
				if (C.End <= T && C.End > PrevEnd) { Prev = &C; PrevEnd = C.End; }
				if (C.Start >= T && C.Start < NextStart) { Next = &C; NextStart = C.Start; }
			}
			const FVector P0 = bHaveContactBall ? LastContactBall : PalmWorld(Prev->Hand) - Down;
			const FVector P1 = PalmWorld(Next->Hand) - Down;
			Target = BBClip::BounceBall(P0, P1, T - PrevEnd, NextStart - PrevEnd, FloorZ);
		}
	}

	BallFromAlpha = FMath::Min(BallFromAlpha + Dt / 0.25f, 1.f);
	const FVector BallW = FMath::Lerp(BallFromWorld, Target, FMath::SmoothStep(0.f, 1.f, BallFromAlpha));
	if (BallW.ContainsNaN() || Target.ContainsNaN())
	{
		return; // never feed NaN into physics/render
	}

	// Spin from the horizontal motion
	if (Dt > KINDA_SMALL_NUMBER)
	{
		const FVector VH = (BallW - Ball->GetActorLocation()) * FVector(1.f, 1.f, 0.f) / Dt;
		const FVector Omega = FVector::CrossProduct(FVector::UpVector, VH) / R;
		const float Rad = Omega.Size() * Dt;
		if (Rad > KINDA_SMALL_NUMBER && Rad < 1.f)
		{
			Ball->SetActorRotation(FQuat(Omega.GetSafeNormal(), Rad) * Ball->GetActorQuat(), ETeleportType::TeleportPhysics);
		}
	}
	Ball->Hold(BallW);
}
