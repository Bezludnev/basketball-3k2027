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
	if (!Mesh)
	{
		Mesh = MoveSet->FallbackMesh.LoadSynchronous();
	}
	AnimIdle = MoveSet->Idle.LoadSynchronous();
	AnimJog = { MoveSet->JogFwd.LoadSynchronous(), MoveSet->JogBwd.LoadSynchronous(),
		MoveSet->JogLeft.LoadSynchronous(), MoveSet->JogRight.LoadSynchronous() };
	if (!Mesh || !AnimIdle)
	{
		UE_LOG(LogTemp, Warning, TEXT("[Basketball3K] Mannequin not found (%s), using the primitive figure"), *MoveSet->FallbackMesh.ToString());
		return false;
	}

	Body->SetSkeletalMesh(Mesh);
	Body->SetAnimInstanceClass(UBBAnimInstance::StaticClass());
	Body->SetVisibility(true);
	bSkeletal = true;
	UE_LOG(LogTemp, Log, TEXT("[Basketball3K] Using the skeletal mesh %s"), *Mesh->GetName());
	SetupMocap();
	return true;
}

FVector UBBCharacterAnimComponent::MeshToActor(const FVector& V) const
{
	// The mannequin faces its +Y; Body is rotated so that it faces the actor's +X
	return Body->GetRelativeTransform().TransformVectorNoScale(V);
}

bool UBBCharacterAnimComponent::AnalyseDribble(UAnimSequence* Seq, FVector2D Window, bool bMirror, FBBDribbleClip& Out)
{
	if (!Seq)
	{
		return false;
	}
	const float Len = FMath::Max(Seq->GetPlayLength(), 0.1f);
	if (Window.Y <= Window.X + 0.1f)
	{
		Window = FVector2D(0.f, Len);
	}
	Out.Seq = Seq;
	Out.Start = FMath::Clamp(float(Window.X), 0.f, Len - 0.1f);
	Out.End = FMath::Clamp(float(Window.Y), Out.Start + 0.1f, Len);
	const FTransform Fix = BBClip::ComputeClipFix(Seq, Out.Start, Out.End);
	Out.Contacts.Reset();
	for (const FBBContact& C : BBClip::FindContacts(Seq))
	{
		if (C.Start >= Out.Start && C.End <= Out.End)
		{
			Out.Contacts.Add(C);
		}
	}
	Out.Velocity = MeshToActor(BBClip::ClipTravel(Seq, Out.Start, Out.End, Fix)) / Out.Length();
	Out.bMirror = bMirror;
	if (bMirror)
	{
		// Mirrored left/right: travel to the other side, the other hand on the ball
		Out.Velocity.Y = -Out.Velocity.Y;
		for (FBBContact& C : Out.Contacts)
		{
			C.Hand = 1 - C.Hand;
		}
	}
	Out.Speed = Out.Velocity.Size2D();
	Out.HandBias = 0.f;
	for (const FBBContact& C : Out.Contacts)
	{
		Out.HandBias += (C.Hand == 1 ? 1.f : -1.f) / Out.Contacts.Num();
	}
	if (UBBAnimInstance* AI = GetAnim())
	{
		AI->SetClipFix(Seq, Fix); // one fix per clip: a clip used with two windows gets the last one
	}
	UE_LOG(LogTemp, Log, TEXT("[Basketball3K] Dribble clip %s%s %.2f-%.2fs: %d contacts, travel fwd %.0f right %.0f cm/s, yaw fix %.0f"),
		*Seq->GetName(), bMirror ? TEXT(" (mirrored)") : TEXT(""), Out.Start, Out.End, Out.Contacts.Num(), Out.Velocity.X, Out.Velocity.Y, Fix.Rotator().Yaw);
	LoadedDribbleClips.Add(Seq);
	return Out.Contacts.Num() > 0;
}

void UBBCharacterAnimComponent::BuildFaceLock(UAnimSequence* Seq, FShotClip& Info) const
{
	// Body kept facing the rim: per-sample yaw fix from the clip's own facing (smoothed over +-0.15 s), no pelvis
	// re-centering (the root stays under the player, the travel moves the actor). Travel is accumulated in the
	// body's facing frame, so running in towards the rim moves the player towards the rim whatever the capture's heading.
	Info.bFaceLock = true;
	Info.Fixes.Reset();
	Info.Travel.Reset();
	const float End = Seq->GetPlayLength();
	FVector Acc = FVector::ZeroVector;
	FVector PrevRoot = BBClip::RootTranslation(Seq, Info.Start);
	for (float T = Info.Start; T <= End + KINDA_SMALL_NUMBER; T += Info.SampleDt)
	{
		const FTransform Smoothed = BBClip::ComputeClipFix(Seq, FMath::Max(T - 0.15f, 0.f), FMath::Min(T + 0.15f, End));
		const FTransform Fix(Smoothed.GetRotation(), FVector::ZeroVector);
		const FVector Root = BBClip::RootTranslation(Seq, T);
		const FVector D = Fix.GetRotation().RotateVector(Root - PrevRoot);
		Acc += MeshToActor(FVector(D.X, D.Y, 0.f));
		PrevRoot = Root;
		Info.Fixes.Add(Fix);
		Info.Travel.Add(Acc);
	}
}

int32 UBBCharacterAnimComponent::SampleIndex(const FShotClip& Info, float ShotTime, float& OutAlpha)
{
	const float F = FMath::Max(ShotTime, 0.f) / Info.SampleDt;
	const int32 I = FMath::Min(FMath::FloorToInt(F), FMath::Max(Info.Fixes.Num() - 2, 0));
	OutAlpha = FMath::Clamp(F - I, 0.f, 1.f);
	return I;
}

void UBBCharacterAnimComponent::SetupMocap()
{
	Dribbles.Reset();
	LoadedDribbleClips.Reset();
	UAnimSequence* Stand = MoveSet->Dribble.LoadSynchronous();
	McShot = MoveSet->Shot.LoadSynchronous();
	FBBDribbleClip StandClip;
	if (!Stand || !McShot || !AnalyseDribble(Stand, MoveSet->DribbleWindow, false, StandClip))
	{
		UE_LOG(LogTemp, Warning, TEXT("[Basketball3K] Mocap clips missing or without hand contacts (%s, %s; run Tools/unreal/retarget_mocap.py), using procedural arms"),
			*MoveSet->Dribble.ToString(), *MoveSet->Shot.ToString());
		return;
	}
	StandClip.bInPlace = true;
	Dribbles.Add(StandClip);
	FBBDribbleClip StandMirror;
	if (AnalyseDribble(Stand, MoveSet->DribbleWindow, true, StandMirror))
	{
		StandMirror.bInPlace = true;
		Dribbles.Add(StandMirror);
	}
	for (const FBBDribbleMove& M : MoveSet->DribbleMoves)
	{
		FBBDribbleClip Move;
		if (AnalyseDribble(M.Clip.LoadSynchronous(), M.Window, M.bMirror, Move) && Move.Speed > 20.f)
		{
			Dribbles.Add(Move);
			// The same move with the ball in the other hand, unless the move set lists it itself
			const bool bListed = MoveSet->DribbleMoves.ContainsByPredicate([&M](const FBBDribbleMove& O)
				{ return O.Clip == M.Clip && O.Window == M.Window && O.bMirror != M.bMirror; });
			FBBDribbleClip Mirrored;
			if (!bListed && AnalyseDribble(M.Clip.LoadSynchronous(), M.Window, !M.bMirror, Mirrored))
			{
				Dribbles.Add(Mirrored);
			}
		}
		else
		{
			UE_LOG(LogTemp, Warning, TEXT("[Basketball3K] Moving dribble %s (%.2f-%.2f) skipped (missing, no contacts or no travel)"),
				*M.Clip.ToString(), M.Window.X, M.Window.Y);
		}
	}

	auto SetupShot = [this](UAnimSequence* Seq, float LeadIn, FShotClip& Info, const TCHAR* What, bool bFaceLock)
	{
		int32 Hand = 1;
		Info.Release = BBClip::FindShotReleaseAnyHand(Seq, Hand);
		Info.Start = FMath::Max(0.f, Info.Release - LeadIn);
		Info.Fix = BBClip::ComputeClipFix(Seq, Info.Start, Info.Release);
		if (bFaceLock)
		{
			BuildFaceLock(Seq, Info);
			Info.Fix = Info.Fixes.Num() > 0 ? Info.Fixes[0] : Info.Fix;
		}
		if (UBBAnimInstance* AI = GetAnim())
		{
			AI->SetClipFix(Seq, Info.Fix);
		}
		float A = 0.f;
		const FVector Travel = bFaceLock && Info.Travel.Num() > 1
			? Info.Travel[SampleIndex(Info, Info.Release - Info.Start, A)]
			: MeshToActor(BBClip::ClipTravel(Seq, Info.Start, Info.Release, Info.Fix));
		UE_LOG(LogTemp, Log, TEXT("[Basketball3K] Mocap %s %s: %.2fs, %s hand, release at %.2fs, played from %.2fs, yaw fix %.0f, travel to release fwd %.0f right %.0f cm"),
			What, *Seq->GetName(), Seq->GetPlayLength(), Hand ? TEXT("right") : TEXT("left"), Info.Release, Info.Start,
			Info.Fix.Rotator().Yaw, Travel.X, Travel.Y);
	};
	SetupShot(McShot, MoveSet->ShotLeadIn, ShotInfo, TEXT("shot"), false);
	McLayup = MoveSet->Layup.LoadSynchronous();
	if (McLayup)
	{
		SetupShot(McLayup, MoveSet->LayupLeadIn, LayupInfo, TEXT("layup"), true);
	}
	else if (!MoveSet->Layup.IsNull())
	{
		UE_LOG(LogTemp, Warning, TEXT("[Basketball3K] Layup clip %s not found, every shot is a jump shot"), *MoveSet->Layup.ToString());
	}

	bMocap = true;
	Cur = 0;
	Prev = INDEX_NONE;
	CurTime = Dribbles[0].Start;
	Fade = 1.f;
	UE_LOG(LogTemp, Log, TEXT("[Basketball3K] Mocap dribble: %d clips including the mirrored ones"), Dribbles.Num());
}

UBBAnimInstance* UBBCharacterAnimComponent::GetAnim() const
{
	return Body ? Cast<UBBAnimInstance>(Body->GetAnimInstance()) : nullptr;
}

int32 UBBCharacterAnimComponent::PickDribbleClip(const FBBAnimFrameInput& In) const
{
	const float Speed = In.LocalVelocity.Size2D();
	// Hysteresis: start moving clips a bit above the threshold, stop a bit below
	const float Threshold = MoveSet->DribbleMoveMinSpeed * (Dribbles[Cur].bInPlace ? 1.1f : 0.7f);
	const bool bHasMoving = Dribbles.ContainsByPredicate([](const FBBDribbleClip& C) { return !C.bInPlace; });
	const float Side = In.DribbleSide >= 0.f ? 1.f : -1.f;
	if (!bHasMoving || Speed < Threshold)
	{
		const int32 SameHand = Dribbles.IndexOfByPredicate([Side](const FBBDribbleClip& C) { return C.bInPlace && C.HandBias * Side > 0.f; });
		return SameHand != INDEX_NONE ? SameHand : 0;
	}
	const FVector Dir = In.LocalVelocity.GetSafeNormal2D();
	int32 Best = Cur;
	float BestDot = -100.f;
	for (int32 i = 0; i < Dribbles.Num(); ++i)
	{
		if (Dribbles[i].bInPlace)
		{
			continue;
		}
		// Direction first, then the clip whose own speed is closest (less time-stretching)
		float Dot = FVector::DotProduct(Dir, Dribbles[i].Velocity.GetSafeNormal2D()) - FMath::Abs(Speed - Dribbles[i].Speed) / 800.f;
		Dot += 0.2f * Side * Dribbles[i].HandBias; // the ball stays in its hand when a clip for it travels the same way
		if (i == Cur)
		{
			Dot += 0.15f; // keep the current clip unless another one clearly fits better
		}
		if (Dot > BestDot)
		{
			BestDot = Dot;
			Best = i;
		}
	}
	return Best;
}

float UBBCharacterAnimComponent::AlignedTime(const FBBDribbleClip& From, float FromTime, const FBBDribbleClip& To) const
{
	// Keep the ball's rhythm: same hand, same point of the contact (or the same time since the release)
	const FBBContact* In = nullptr;
	const FBBContact* Last = nullptr;
	for (const FBBContact& C : From.Contacts)
	{
		if (FromTime >= C.Start && FromTime <= C.End) { In = &C; break; }
		if (C.End <= FromTime && (!Last || C.End > Last->End)) { Last = &C; }
	}
	float SinceRelease = 0.f;
	if (!In && !Last && From.Contacts.Num() > 0)
	{
		Last = &From.Contacts.Last(); // released in the previous loop
		SinceRelease = (FromTime - From.Start) + (From.End - Last->End);
	}
	else if (Last)
	{
		SinceRelease = FromTime - Last->End;
	}
	auto FindHand = [&To](int32 Hand) -> const FBBContact*
	{
		for (const FBBContact& C : To.Contacts)
		{
			if (C.Hand == Hand) return &C;
		}
		return To.Contacts.Num() > 0 ? &To.Contacts[0] : nullptr;
	};
	if (In)
	{
		const float F = (FromTime - In->Start) / FMath::Max(In->End - In->Start, 0.01f);
		if (const FBBContact* C = FindHand(In->Hand))
		{
			return FMath::Lerp(C->Start, C->End, F);
		}
	}
	else if (Last)
	{
		if (const FBBContact* C = FindHand(Last->Hand))
		{
			// Not past the next catch of the new clip
			float NextStart = To.End;
			for (const FBBContact& N : To.Contacts)
			{
				if (N.Start > C->End) { NextStart = N.Start; break; }
			}
			return FMath::Min(C->End + SinceRelease, FMath::Max(NextStart - 0.05f, C->End));
		}
	}
	return To.Start;
}

void UBBCharacterAnimComponent::SwitchDribble(int32 NewClip)
{
	const float NewTime = AlignedTime(Dribbles[Cur], CurTime, Dribbles[NewClip]);
	Prev = Cur;
	PrevTime = CurTime;
	PrevRate = CurRate;
	Cur = NewClip;
	CurTime = NewTime;
	Fade = 0.f;
	SinceSwitch = 0.f;
	bReblendBall = true;
}

void UBBCharacterAnimComponent::ResumeDribble(const FBBAnimFrameInput& In)
{
	// After a procedural crossover the ball is in In.DribbleSide's hand: continue from a contact of that hand
	SwitchDribble(PickDribbleClip(In));
	const int32 Hand = In.DribbleSide >= 0.f ? 1 : 0;
	for (const FBBContact& C : Dribbles[Cur].Contacts)
	{
		if (C.Hand == Hand)
		{
			CurTime = C.Start;
			break;
		}
	}
}

float UBBCharacterAnimComponent::GetBallSide() const
{
	if (!Dribbles.IsValidIndex(Cur) || Dribbles[Cur].Contacts.Num() == 0)
	{
		return 1.f;
	}
	const TArray<FBBContact>& Contacts = Dribbles[Cur].Contacts;
	const FBBContact* Last = &Contacts.Last(); // released in the previous loop
	for (const FBBContact& C : Contacts)
	{
		if (C.Start <= CurTime)
		{
			Last = &C;
		}
	}
	return Last->Hand == 1 ? 1.f : -1.f;
}

float UBBCharacterAnimComponent::IdleTime() const
{
	const float Len = AnimIdle ? AnimIdle->GetPlayLength() : 1.f;
	FVector2D W = MoveSet->IdleWindow;
	if (W.Y <= W.X + 0.1f)
	{
		W = FVector2D(0.f, Len);
	}
	W.X = FMath::Clamp(W.X, 0.f, Len);
	W.Y = FMath::Clamp(W.Y, W.X + 0.1f, Len);
	// Back and forth: no pop at the loop seam
	const float Span = W.Y - W.X;
	const float P = FMath::Fmod(IdleClock, 2.f * Span);
	return W.X + (P < Span ? P : 2.f * Span - P);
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

	const FVector& LocalVel = In.LocalVelocity;
	const float Speed = LocalVel.Size2D();
	IdleClock += Dt;
	AI->SetStyle(In.Style);

	if (bMocap)
	{
		UpdateShotFacing();

		// --- Dribble clips drive the whole body (in place / on the move), each with its own clock ---
		SinceSwitch += Dt;
		if (bPrevProceduralBall && !In.bProceduralBall && In.bDribbling)
		{
			ResumeDribble(In);
		}
		bPrevProceduralBall = In.bProceduralBall;
		if (!In.bShooting && !In.bProceduralBall)
		{
			const int32 Want = PickDribbleClip(In);
			if (Want != Cur && SinceSwitch > 0.3f)
			{
				SwitchDribble(Want);
			}
		}
		// Steps match the ground speed on the move; the dribble in place keeps its own rhythm
		CurRate = Dribbles[Cur].bInPlace ? 1.f : FMath::Clamp(Speed / FMath::Max(Dribbles[Cur].Speed, 1.f), MoveSet->DribbleMinRate, MoveSet->DribbleMaxRate);
		CurTime += Dt * CurRate;
		const float Blend = MoveSet->DribbleSwitchBlend;
		if (CurTime >= Dribbles[Cur].End - Blend * CurRate && Fade >= 1.f)
		{
			// End of the loop window: cross-fade into its start (the takes are raw, the ends don't match)
			SwitchDribble(Cur);
		}
		CurTime = FMath::Min(CurTime, Dribbles[Cur].End);
		const FBBDribbleClip& C = Dribbles[Cur];
		if (Prev != INDEX_NONE)
		{
			// The fading clip may run a little past its window: clip data is there, just clamp to the clip
			PrevTime = FMath::Min(PrevTime + Dt * PrevRate, Dribbles[Prev].Seq->GetPlayLength());
			Fade = FMath::Min(Fade + Dt / MoveSet->DribbleSwitchBlend, 1.f);
			if (Fade >= 1.f)
			{
				Prev = INDEX_NONE;
			}
		}
		UAnimSequence* PrevSeq = Prev != INDEX_NONE ? Dribbles[Prev].Seq : nullptr;
		const bool bPrevMirror = Prev != INDEX_NONE && Dribbles[Prev].bMirror;
		const float PrevWeight = PrevSeq ? 1.f - FMath::SmoothStep(0.f, 1.f, Fade) : 0.f;

		// Without the ball, standing: the idle (CMU has no empty-handed idle). Cross-faded in and out.
		const bool bIdle = !In.bBallHeld && Dribbles[Cur].bInPlace;
		IdleWeight = FMath::FInterpConstantTo(IdleWeight, bIdle ? 1.f : 0.f, Dt, 1.f / 0.3f);
		const float IdleW = FMath::SmoothStep(0.f, 1.f, IdleWeight);
		if (IdleW >= 0.999f)
		{
			AI->SetBaseAt(AnimIdle, IdleTime(), nullptr, 0.f, 0.f);
		}
		else if (IdleW > 0.001f)
		{
			AI->SetBaseAt(C.Seq, CurTime, AnimIdle, IdleTime(), IdleW, C.bMirror, false);
		}
		else
		{
			AI->SetBaseAt(C.Seq, CurTime, PrevSeq, PrevTime, PrevWeight, C.bMirror, bPrevMirror);
		}
		// Without the ball on the move: legs from the moving dribble, arms from the idle
		const bool bEmptyHandsMoving = !In.bBallHeld && !Dribbles[Cur].bInPlace;
		AI->SetUpper(bEmptyHandsMoving ? AnimIdle.Get() : nullptr, IdleTime(), bEmptyHandsMoving ? 1.f : 0.f);
	}
	else
	{
		// --- No mocap: mannequin idle <-> jog in the dominant direction, play rate matched to the speed ---
		const float JogSpeed = FMath::Max(MoveSet->JogAnimSpeed, 1.f);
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
		AI->SetBase(AnimIdle, Jog, Jog ? K : 0.f, Rate);
	}

	// Arms: IK to the procedural hands while we have the ball or shoot (mocap needs it only on request)
	const float Target = (In.bProceduralArms || (!bMocap && (In.bBallHeld || In.bShooting))) ? 1.f : 0.f;
	ArmIKAlpha = FMath::FInterpTo(ArmIKAlpha, Target, Dt, bMocap && Target > 0.f ? 20.f : 8.f);
	if (ArmIKAlpha < 0.001f)
	{
		ArmIKAlpha = 0.f;
	}
	const FTransform ToCS = Body->GetRelativeTransform();
	AI->SetArmIK(ArmIKAlpha,
		ToCS.InverseTransformPosition(WristLocal[0]), ToCS.InverseTransformPosition(ElbowLocal[0]),
		ToCS.InverseTransformPosition(WristLocal[1]), ToCS.InverseTransformPosition(ElbowLocal[1]));
}

bool UBBCharacterAnimComponent::PlayShot(EBBShotKind Kind, FBBShotTiming& Out)
{
	UBBAnimInstance* AI = bMocap ? GetAnim() : nullptr;
	if (!AI)
	{
		return false;
	}
	const bool bLayup = Kind == EBBShotKind::Layup && McLayup;
	PlayingShot = bLayup ? McLayup.Get() : McShot.Get();
	PlayingInfo = bLayup ? &LayupInfo : &ShotInfo;
	PlayingTime = 0.f;
	LastRootMotionTime = 0.f;
	UpdateShotFacing();

	AI->PlayAction(PlayingShot, MoveSet->ShotBlendIn, MoveSet->ShotBlendOut, 1.f, PlayingInfo->Start);
	Out.Kind = bLayup ? EBBShotKind::Layup : EBBShotKind::JumpShot;
	Out.ReleaseAt = PlayingInfo->Release - PlayingInfo->Start;
	Out.EndAt = FMath::Min(PlayingShot->GetPlayLength() - PlayingInfo->Start, Out.ReleaseAt + MoveSet->ShotFollowThrough);
	Out.Travel = FVector::ZeroVector;
	if (PlayingInfo->bFaceLock && PlayingInfo->Travel.Num() > 1)
	{
		float A = 0.f;
		const int32 I = SampleIndex(*PlayingInfo, Out.ReleaseAt, A);
		Out.Travel = FMath::Lerp(PlayingInfo->Travel[I], PlayingInfo->Travel[I + 1], A);
	}
	return true;
}

void UBBCharacterAnimComponent::StopShot()
{
	if (UBBAnimInstance* AI = bMocap ? GetAnim() : nullptr)
	{
		AI->StopAction(MoveSet->ShotBlendOut);
	}
	PlayingShot = nullptr;
	PlayingInfo = nullptr;
}

void UBBCharacterAnimComponent::UpdateShotFacing()
{
	// Layup: re-aim the clip every frame so the body keeps facing the rim (the capture turns ~90 degrees)
	if (!PlayingShot || !PlayingInfo || !PlayingInfo->bFaceLock || PlayingInfo->Fixes.Num() < 2)
	{
		return;
	}
	float A = 0.f;
	const int32 I = SampleIndex(*PlayingInfo, PlayingTime, A);
	const FQuat Q = FQuat::Slerp(PlayingInfo->Fixes[I].GetRotation(), PlayingInfo->Fixes[I + 1].GetRotation(), A).GetNormalized();
	if (UBBAnimInstance* AI = GetAnim())
	{
		AI->SetClipFix(PlayingShot, FTransform(Q));
	}
}

FVector UBBCharacterAnimComponent::TakeShotRootMotion(float ShotTime)
{
	PlayingTime = ShotTime;
	if (!PlayingShot || !PlayingInfo || !PlayingInfo->bFaceLock || PlayingInfo->Travel.Num() < 2 || ShotTime <= LastRootMotionTime)
	{
		return FVector::ZeroVector;
	}
	auto At = [this](float T)
	{
		float A = 0.f;
		const int32 I = SampleIndex(*PlayingInfo, T, A);
		return FMath::Lerp(PlayingInfo->Travel[I], PlayingInfo->Travel[I + 1], A);
	};
	const FVector D = At(ShotTime) - At(LastRootMotionTime);
	LastRootMotionTime = ShotTime;
	return D;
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
	// Two hands on the sides of the ball -> between the palms; one hand under the ball -> above the higher palm
	const FVector L = PalmWorld(0), Rp = PalmWorld(1);
	const float R = BBBallDims::Radius;
	const float Apart = FMath::SmoothStep(2.f * R + 6.f, 2.f * R + 22.f, float(FVector::Dist(L, Rp)));
	const FVector& Top = L.Z > Rp.Z + 5.f ? L : Rp; // left-handed layups carry the ball on the left palm
	return FMath::Lerp((L + Rp) * 0.5f, Top + FVector(0.f, 0.f, R + 2.f), Apart);
}

void UBBCharacterAnimComponent::UpdateBall(float Dt, ABBBall* Ball, const FBBAnimFrameInput& In, float FloorZ)
{
	if (!bMocap || !Ball || !GetAnim())
	{
		return;
	}

	if (!In.bBallHeld)
	{
		bPrevHeld = false;
		bHaveContactBall = false;
		return;
	}

	if (In.bProceduralBall != bBallWasProcedural)
	{
		bReblendBall = true;
		bBallWasProcedural = In.bProceduralBall;
	}
	if (!bPrevHeld || bReblendBall)
	{
		// Ball comes back into the hands (after a shot) or the dribble clip changed: blend from where it is
		BallFromWorld = Ball->GetActorLocation();
		BallFromAlpha = 0.f;
		bReblendBall = false;
	}
	bPrevHeld = true;

	const FBBDribbleClip& C = Dribbles[Cur];
	const float Len = C.Length();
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
	else if (In.bProceduralBall)
	{
		Target = Body->GetOwner()->GetActorTransform().TransformPosition(In.BallLocal);
		bHaveContactBall = false;
	}
	else
	{
		const float T = CurTime;
		const FBBContact* InHand = nullptr;
		for (const FBBContact& Ct : C.Contacts)
		{
			if (T >= Ct.Start && T <= Ct.End) { InHand = &Ct; break; }
		}
		if (InHand)
		{
			Target = PalmWorld(InHand->Hand) - Down;
			// Kept relative to the player: the ball leaves the hand with the player's speed
			LastContactBall = Body->GetOwner()->GetActorTransform().InverseTransformPosition(Target);
			bHaveContactBall = true;
		}
		else
		{
			// Previous release and next catch (wrapping around the loop)
			const FBBContact* PrevC = &C.Contacts.Last();
			float PrevEnd = PrevC->End - Len;
			const FBBContact* NextC = &C.Contacts[0];
			float NextStart = NextC->Start + Len;
			for (const FBBContact& Ct : C.Contacts)
			{
				if (Ct.End <= T && Ct.End > PrevEnd) { PrevC = &Ct; PrevEnd = Ct.End; }
				if (Ct.Start >= T && Ct.Start < NextStart) { NextC = &Ct; NextStart = Ct.Start; }
			}
			const FVector P0 = bHaveContactBall ? Body->GetOwner()->GetActorTransform().TransformPosition(LastContactBall) : PalmWorld(PrevC->Hand) - Down;
			const FVector P1 = PalmWorld(NextC->Hand) - Down;
			// Clip time runs at CurRate: convert the bounce to real time so gravity stays 980
			const float Rate = FMath::Max(CurRate, 0.1f);
			Target = BBClip::BounceBall(P0, P1, (T - PrevEnd) / Rate, (NextStart - PrevEnd) / Rate, FloorZ);
		}
	}

	BallFromAlpha = FMath::Min(BallFromAlpha + Dt / (In.bProceduralBall ? 0.1f : 0.25f), 1.f);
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
