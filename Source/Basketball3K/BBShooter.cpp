#include "BBShooter.h"

#include "BBBall.h"
#include "BBAnimInstance.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "BBHoop.h"
#include "BBUtils.h"
#include "Camera/CameraComponent.h"
#include "Components/StaticMeshComponent.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"

namespace
{
	// Body parts (index into Parts)
	enum EPart : int32
	{
		P_Torso, P_Head, P_Neck, P_Hips,
		P_ShoulderL, P_ShoulderR, P_UpperArmL, P_UpperArmR, P_ElbowL, P_ElbowR, P_ForeArmL, P_ForeArmR, P_HandL, P_HandR,
		P_ThighL, P_ThighR, P_KneeL, P_KneeR, P_ShinL, P_ShinR, P_FootL, P_FootR,
		P_PartCount
	};

	// Skeleton, cm. Local space: X = towards the hoop, Y = right, Z = up, origin on the floor.
	constexpr float PelvisHeight = 95.f;
	constexpr float UpperArmLen = 30.f, ForeArmLen = 28.f;
	constexpr float ThighLen = 47.f, ShinLen = 46.f;
	constexpr float HandLen = 17.f, HandThick = 2.5f, PalmCenter = 8.f;

	// Shot timeline, seconds (one-motion jump shot, right-handed):
	// 0.00 hold -> 0.16 dip -> 0.38 set point above the forehead -> 0.45 take-off
	// -> 0.56 release just before the apex (0.60) -> wrist flick / gooseneck -> 0.76 landing -> 1.50 rest
	constexpr float ReleaseTime = 0.56f;
	constexpr float AnimEnd = 1.5f;

	const FVector HandRest(4.f, 24.f, -12.f);    // wrist with arms down (Y mirrored for left)
	const FVector HoldWrist(24.f, 14.5f, 6.f);   // right wrist holding the ball at the waist

	const FLinearColor Jersey(0.1f, 0.25f, 0.75f);
	const FLinearColor Shorts(0.08f, 0.15f, 0.45f);
	const FLinearColor Skin(0.62f, 0.42f, 0.3f);
	const FLinearColor Shoes(0.08f, 0.08f, 0.08f);

	struct FAnimKey
	{
		float T;
		FVector V;
		FAnimKey(float InT, float S) : T(InT), V(S, 0.f, 0.f) {}
		FAnimKey(float InT, const FVector& InV) : T(InT), V(InV) {}
	};

	// Monotone cubic Hermite spline through the keys: C1-smooth (no velocity jumps at keys, unlike
	// chained ease-in/out segments which stop at every key) and no overshoot past a key value.
	FVector Spline(const TArray<FAnimKey>& K, float T)
	{
		const int32 N = K.Num();
		if (T <= K[0].T) return K[0].V;
		if (T >= K[N - 1].T) return K[N - 1].V;

		auto Tangent = [&K, N](int32 j)
		{
			FVector M = FVector::ZeroVector;
			if (j <= 0 || j >= N - 1) return M;
			const FVector D0 = (K[j].V - K[j - 1].V) / (K[j].T - K[j - 1].T);
			const FVector D1 = (K[j + 1].V - K[j].V) / (K[j + 1].T - K[j].T);
			for (int32 c = 0; c < 3; ++c)
			{
				if (D0[c] * D1[c] > 0.f)
				{
					const double Limit = 3.0 * FMath::Min(FMath::Abs(D0[c]), FMath::Abs(D1[c]));
					M[c] = FMath::Sign(D0[c]) * FMath::Min(FMath::Abs(0.5 * (D0[c] + D1[c])), Limit);
				}
			}
			return M;
		};

		int32 i = 1;
		while (T > K[i].T) ++i;
		const float H = K[i].T - K[i - 1].T;
		const float U = (T - K[i - 1].T) / H, U2 = U * U, U3 = U2 * U;
		return (2.f * U3 - 3.f * U2 + 1.f) * K[i - 1].V + (U3 - 2.f * U2 + U) * H * Tangent(i - 1)
			+ (-2.f * U3 + 3.f * U2) * K[i].V + (U3 - U2) * H * Tangent(i);
	}
	float SplineF(const TArray<FAnimKey>& K, float T) { return float(Spline(K, T).X); }

	// Finger direction and palm normal of a hand. PalmSide = palm normal at Roll 0.
	void HandFrame(float AngleDeg, const FVector& PalmSide, float Roll, FVector& OutDir, FVector& OutPalm)
	{
		const float A = FMath::DegreesToRadians(AngleDeg);
		OutDir = FVector(FMath::Cos(A), 0.f, FMath::Sin(A));
		const FVector InPlane(FMath::Sin(A), 0.f, -FMath::Cos(A)); // palm up when the fingers point back
		OutPalm = FMath::Lerp(PalmSide, InPlane, Roll).GetSafeNormal();
	}

	// Ball center for a hand: resting on the palm.
	FVector BallOnHand(const FVector& Wrist, const FVector& Dir, const FVector& Palm)
	{
		return Wrist + Dir * PalmCenter + Palm * (BBBallDims::Radius + HandThick);
	}

	// --- Dribble cycle, from real ball physics (g = 9.8 m/s^2, 56 cm drop, floor restitution ~0.78) ---
	// One cycle: push down -> floor -> rise (slowing under gravity) -> hand catches the ball while it still rises,
	// rides it up and pushes it down again. Nominal seconds, time-scaled to the actual dribble period.
	constexpr float DribbleG = 980.f, DribbleH = 56.f, DribbleVCatch = 50.f;
	constexpr float DribbleTDown = 0.16f, DribbleTUp = 0.29f, DribbleTHand = 0.12f;
	constexpr float DribbleTFlight = DribbleTDown + DribbleTUp, DribbleTTotal = DribbleTFlight + DribbleTHand;
	constexpr float DribbleVPush = (DribbleH - 0.5f * DribbleG * DribbleTDown * DribbleTDown) / DribbleTDown; // ~2.7 m/s
	constexpr float DribbleVRise = (DribbleH + 0.5f * DribbleG * DribbleTUp * DribbleTUp) / DribbleTUp;       // ~3.4 m/s

	struct FDribbleSample
	{
		float Ball = 1.f;   // ball center height, 0 = on the floor, 1 = in the hand (release height)
		float Hand = 1.f;   // contact point of the hand, same units
		float Flight = 0.f; // 0..1 while the ball is away from the hand
		bool bInHand = false;
		float Wrist = 0.f;  // finger angle offset, deg (negative = flexed down, pushing)
	};

	float Hermite01(float S, float P, float M0, float M1)
	{
		const float S2 = S * S, S3 = S2 * S;
		return P + (S3 - 2.f * S2 + S) * M0 + (S3 - S2) * M1;
	}

	// U = 0 at the release (ball leaves the fingertips going down).
	FDribbleSample SampleDribble(float U)
	{
		FDribbleSample O;
		const float F = FMath::Frac(U) * DribbleTTotal;
		if (F < DribbleTFlight)
		{
			const float Up = F - DribbleTDown;
			const float Z = F < DribbleTDown
				? DribbleH - DribbleVPush * F - 0.5f * DribbleG * F * F
				: DribbleVRise * Up - 0.5f * DribbleG * Up * Up;
			O.Flight = F / DribbleTFlight;
			// Hand follows the push a little, then comes back up to meet the ball at the catch speed
			const float Hand = Hermite01(O.Flight, DribbleH, -0.35f * DribbleVPush * DribbleTFlight, DribbleVCatch * DribbleTFlight);
			O.Ball = Z / DribbleH;
			O.Hand = Hand / DribbleH;
			O.Wrist = FMath::Lerp(-30.f, 10.f, FMath::SmoothStep(0.f, 1.f, O.Flight));
		}
		else
		{
			// Catch, cushion (ball rides up a few cm with the hand) and push
			const float S = (F - DribbleTFlight) / DribbleTHand;
			const float Z = Hermite01(S, DribbleH, DribbleVCatch * DribbleTHand, -DribbleVPush * DribbleTHand);
			O.Ball = O.Hand = Z / DribbleH;
			O.bInHand = true;
			O.Flight = 1.f;
			O.Wrist = FMath::Lerp(10.f, -30.f, FMath::SmoothStep(0.2f, 1.f, S)); // wrist snaps down on the push
		}
		return O;
	}

	// Forward lean around the pelvis (positive = top goes towards the hoop).
	FVector Lean(const FVector& RelToPelvis, float Deg)
	{
		float S, C;
		FMath::SinCos(&S, &C, FMath::DegreesToRadians(Deg));
		return FVector(RelToPelvis.X * C + RelToPelvis.Z * S, RelToPelvis.Y, -RelToPelvis.X * S + RelToPelvis.Z * C);
	}

	// Analytic two-bone IK. Returns the middle joint, writes the (reach-clamped) end point.
	FVector SolveTwoBone(const FVector& RootP, const FVector& Target, const FVector& PoleDir, float L1, float L2, FVector& OutEnd)
	{
		const FVector ToT = Target - RootP;
		float Dist = ToT.Size();
		const FVector Dir = Dist > KINDA_SMALL_NUMBER ? ToT / Dist : FVector::UpVector;
		Dist = FMath::Clamp(Dist, FMath::Abs(L1 - L2) + 0.01f, L1 + L2 - 0.01f);
		OutEnd = RootP + Dir * Dist;

		const float A = (L1 * L1 - L2 * L2 + Dist * Dist) / (2.f * Dist);
		const float H = FMath::Sqrt(FMath::Max(L1 * L1 - A * A, 0.f));
		FVector Bend = PoleDir - Dir * FVector::DotProduct(PoleDir, Dir);
		if (!Bend.Normalize())
		{
			Bend = FVector::CrossProduct(Dir, FVector::RightVector).GetSafeNormal();
		}
		return RootP + Dir * A + Bend * H;
	}
}

FBBPose FBBPose::Blend(const FBBPose& A, const FBBPose& B, float Alpha)
{
	FBBPose R;
	R.Pelvis = FMath::Lerp(A.Pelvis, B.Pelvis, Alpha);
	R.Lean = FMath::Lerp(A.Lean, B.Lean, Alpha);
	R.FootLift = FMath::Lerp(A.FootLift, B.FootLift, Alpha);
	R.HeelLift = FMath::Lerp(A.HeelLift, B.HeelLift, Alpha);
	R.RWrist = FMath::Lerp(A.RWrist, B.RWrist, Alpha);
	R.LWrist = FMath::Lerp(A.LWrist, B.LWrist, Alpha);
	R.RAngle = FMath::Lerp(A.RAngle, B.RAngle, Alpha);
	R.LAngle = FMath::Lerp(A.LAngle, B.LAngle, Alpha);
	R.RRoll = FMath::Lerp(A.RRoll, B.RRoll, Alpha);
	R.LOnBall = FMath::Lerp(A.LOnBall, B.LOnBall, Alpha);
	R.LRoll = FMath::Lerp(A.LRoll, B.LRoll, Alpha);
	R.Sway = FMath::Lerp(A.Sway, B.Sway, Alpha);
	R.Stance = FMath::Lerp(A.Stance, B.Stance, Alpha);
	R.Dribble = FMath::Lerp(A.Dribble, B.Dribble, Alpha);
	return R;
}

ABBShooter::ABBShooter()
{
	PrimaryActorTick.bCanEverTick = true;
	// After animation: the ball is placed from the final hand bones of this frame
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;

	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);

	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
	Camera->SetupAttachment(Root);
	Camera->SetRelativeLocation(FVector(-560.f, 240.f, 250.f)); // far enough to see the whole body and the dribble
	Camera->SetFieldOfView(70.f);
	Camera->bUsePawnControlRotation = false;

	// UE5 mannequin faces +Y: rotate so it faces the actor's +X (towards the hoop)
	Body = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("Body"));
	Body->SetupAttachment(Root);
	Body->SetRelativeRotation(FRotator(0.f, -90.f, 0.f));
	Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Body->SetVisibility(false);
}

void ABBShooter::BeginPlay()
{
	Super::BeginPlay();

	BuildBody();
	SetupSkeletal();

	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Ball = GetWorld()->SpawnActor<ABBBall>(GetActorLocation() + FVector(0, 0, 120.f), FRotator::ZeroRotator, Params);

	ResolveWorldRefs();
	ResetGame();
}

void ABBShooter::BuildBody()
{
	Parts.SetNum(P_PartCount);
	auto Make = [this](EPart P, UStaticMesh* Mesh, const FLinearColor& Color)
	{
		UStaticMeshComponent* C = BB::AddMesh(this, Root, Mesh, FVector::ZeroVector, FRotator::ZeroRotator, FVector(10.f), Color, false);
		Parts[P] = C;
	};
	Make(P_Torso, BB::Cylinder(), Jersey);
	Make(P_Head, BB::Sphere(), Skin);
	Make(P_Neck, BB::Cylinder(), Skin);
	Make(P_Hips, BB::Cylinder(), Shorts);
	// Sphere joints hide the seams between cylinders -> the figure reads as one smooth body
	Make(P_ShoulderL, BB::Sphere(), Jersey);
	Make(P_ShoulderR, BB::Sphere(), Jersey);
	Make(P_UpperArmL, BB::Cylinder(), Skin);
	Make(P_UpperArmR, BB::Cylinder(), Skin);
	Make(P_ElbowL, BB::Sphere(), Skin);
	Make(P_ElbowR, BB::Sphere(), Skin);
	Make(P_ForeArmL, BB::Cylinder(), Skin);
	Make(P_ForeArmR, BB::Cylinder(), Skin);
	Make(P_HandL, BB::Sphere(), Skin);   // stretched into a flat ellipsoid palm
	Make(P_HandR, BB::Sphere(), Skin);
	Make(P_ThighL, BB::Cylinder(), Shorts);
	Make(P_ThighR, BB::Cylinder(), Shorts);
	Make(P_KneeL, BB::Sphere(), Skin);
	Make(P_KneeR, BB::Sphere(), Skin);
	Make(P_ShinL, BB::Cylinder(), Skin);
	Make(P_ShinR, BB::Cylinder(), Skin);
	Make(P_FootL, BB::Cube(), Shoes);
	Make(P_FootR, BB::Cube(), Shoes);
}

void ABBShooter::SetupSkeletal()
{
	bSkeletal = false;
	if (!bUseSkeletalCharacter)
	{
		return;
	}
	USkeletalMesh* Mesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple"), nullptr, LOAD_NoWarn | LOAD_Quiet);
	auto Anim = [](const TCHAR* Path) { return LoadObject<UAnimSequence>(nullptr, Path, nullptr, LOAD_NoWarn | LOAD_Quiet); };
	AnimIdle = Anim(TEXT("/Game/Characters/Mannequins/Anims/Unarmed/MM_Idle.MM_Idle"));
	AnimJog = {
		Anim(TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Jog/MF_Unarmed_Jog_Fwd.MF_Unarmed_Jog_Fwd")),
		Anim(TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Jog/MF_Unarmed_Jog_Bwd.MF_Unarmed_Jog_Bwd")),
		Anim(TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Jog/MF_Unarmed_Jog_Left.MF_Unarmed_Jog_Left")),
		Anim(TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Jog/MF_Unarmed_Jog_Right.MF_Unarmed_Jog_Right")) };
	if (!Mesh || !AnimIdle)
	{
		UE_LOG(LogTemp, Warning, TEXT("[Basketball3K] Mannequin not found in Content/Characters/Mannequins, using the primitive figure"));
		return;
	}

	Body->SetSkeletalMesh(Mesh);
	Body->SetAnimInstanceClass(UBBAnimInstance::StaticClass());
	Body->SetVisibility(true);
	for (UStaticMeshComponent* Part : Parts)
	{
		Part->SetVisibility(false);
	}
	bSkeletal = true;
	UE_LOG(LogTemp, Log, TEXT("[Basketball3K] Using the skeletal mannequin"));
	SetupMocap();
}

void ABBShooter::UpdateSkeletal(float Dt, const FBBPose& P, const FVector (&WristLocal)[2], const FVector (&ElbowLocal)[2])
{
	UBBAnimInstance* AI = Cast<UBBAnimInstance>(Body->GetAnimInstance());
	if (!AI)
	{
		return;
	}

	// Body goes up with the jump; legs/torso come from the animations
	Body->SetRelativeLocation(FVector(0.f, 0.f, bMocap ? 0.f : P.FootLift)); // mocap clips jump by themselves

	// Locomotion: idle <-> jog in the dominant direction, play rate matched to the speed
	const FVector LocalVel = GetActorTransform().InverseTransformVectorNoScale(MoveVelocity);
	const float Speed = LocalVel.Size2D();
	const float K = FMath::Clamp(Speed / FMath::Max(JogAnimSpeed * 0.6f, 1.f), 0.f, 1.f);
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
	const float Rate = Speed > 10.f ? FMath::Clamp(Speed / FMath::Max(JogAnimSpeed, 1.f), 0.6f, 1.5f) : 1.f;
	AI->SetBase(AnimIdle, Jog, Jog ? K : 0.f, Rate);

	if (bMocap)
	{
		// Mocap drives the whole body; legs blend from the dribble clip into the jog when moving
		AI->SetBase(bBallHeld ? McDribble.Get() : AnimIdle.Get(), Jog, Jog ? K : 0.f, Rate);
	}

	// Arms: IK to the procedural hands (ball handling) while we have the ball or shoot (not needed with mocap)
	const float Target = (!bMocap && (bBallHeld || AnimTime >= 0.f)) ? 1.f : 0.f;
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

namespace
{
	const TCHAR* PalmBoneNames[2][2] = { { TEXT("middle_01_l"), TEXT("hand_l") }, { TEXT("middle_01_r"), TEXT("hand_r") } };

	int32 FindPalmBone(const FReferenceSkeleton& Ref, int32 Hand)
	{
		for (const TCHAR* N : PalmBoneNames[Hand])
		{
			const int32 I = Ref.FindBoneIndex(FName(N));
			if (I != INDEX_NONE) return I;
		}
		return INDEX_NONE;
	}

	// Component-space bone position of a clip at time T (root XY locked like in the anim instance)
	FVector ClipBoneCS(const UAnimSequence* Seq, const FReferenceSkeleton& Ref, int32 Bone, float T)
	{
		FTransform Acc = FTransform::Identity;
		const FAnimExtractContext Ctx(double(T), false);
		for (int32 i = Bone; i != INDEX_NONE; i = Ref.GetParentIndex(i))
		{
			FTransform L;
			Seq->GetBoneTransform(L, FSkeletonPoseBoneIndex(i), Ctx, false);
			if (i == 0)
			{
				L.SetTranslation(FVector(0.f, 0.f, L.GetTranslation().Z));
			}
			Acc = Acc * L;
		}
		return Acc.GetLocation();
	}

	// Hand contacts in a dribble clip: each hand "top -> lowest point" stroke that ends low enough is a catch -> push
	TArray<FBBContact> FindContacts(const UAnimSequence* Seq)
	{
		TArray<FBBContact> Out;
		const USkeleton* Sk = Seq ? Seq->GetSkeleton() : nullptr;
		if (!Sk)
		{
			return Out;
		}
		const FReferenceSkeleton& Ref = Sk->GetReferenceSkeleton();
		const float Dt = 1.f / 60.f;
		const int32 N = FMath::Max(2, FMath::FloorToInt(Seq->GetPlayLength() / Dt));
		for (int32 Hand = 0; Hand < 2; ++Hand)
		{
			const int32 Bone = FindPalmBone(Ref, Hand);
			if (Bone == INDEX_NONE)
			{
				continue;
			}
			TArray<float> Z;
			Z.SetNum(N);
			for (int32 i = 0; i < N; ++i)
			{
				Z[i] = float(ClipBoneCS(Seq, Ref, Bone, i * Dt).Z);
			}
			// Extrema with hysteresis (ignores small wobbles)
			constexpr float Hys = 6.f;
			TArray<TPair<int32, bool>> Ext; // index, is max
			int32 Dir = 1, ExtI = 0;
			for (int32 i = 1; i < N; ++i)
			{
				if (Dir > 0)
				{
					if (Z[i] > Z[ExtI]) ExtI = i;
					else if (Z[ExtI] - Z[i] > Hys) { Ext.Add({ ExtI, true }); Dir = -1; ExtI = i; }
				}
				else
				{
					if (Z[i] < Z[ExtI]) ExtI = i;
					else if (Z[i] - Z[ExtI] > Hys) { Ext.Add({ ExtI, false }); Dir = 1; ExtI = i; }
				}
			}
			for (int32 k = 0; k + 1 < Ext.Num(); ++k)
			{
				if (Ext[k].Value && !Ext[k + 1].Value)
				{
					const float Top = Z[Ext[k].Key], Low = Z[Ext[k + 1].Key];
					if (Top - Low > 12.f && Low < 95.f)
					{
						FBBContact C;
						C.Start = Ext[k].Key * Dt;
						C.End = Ext[k + 1].Key * Dt;
						C.Hand = Hand;
						Out.Add(C);
					}
				}
			}
		}
		Out.Sort([](const FBBContact& A, const FBBContact& B) { return A.Start < B.Start; });
		return Out;
	}

	// Facing + pelvis offset correction so the clip faces the mannequin's forward (+Y) and stands at the origin
	FTransform ComputeClipFix(const UAnimSequence* Seq, float T0, float T1)
	{
		const FReferenceSkeleton& Ref = Seq->GetSkeleton()->GetReferenceSkeleton();
		const int32 CL = Ref.FindBoneIndex(TEXT("clavicle_l")), CR = Ref.FindBoneIndex(TEXT("clavicle_r"));
		const int32 Pelvis = Ref.FindBoneIndex(TEXT("pelvis"));
		if (CL == INDEX_NONE || CR == INDEX_NONE || Pelvis == INDEX_NONE)
		{
			return FTransform::Identity;
		}
		FVector Fwd = FVector::ZeroVector, Pel = FVector::ZeroVector;
		constexpr int32 N = 24;
		for (int32 i = 0; i < N; ++i)
		{
			const float T = FMath::Lerp(T0, T1, (i + 0.5f) / N);
			const FVector Right = ClipBoneCS(Seq, Ref, CR, T) - ClipBoneCS(Seq, Ref, CL, T);
			Fwd += FVector::CrossProduct(Right, FVector::UpVector).GetSafeNormal2D(); // mannequin: right = -X, forward = +Y
			Pel += ClipBoneCS(Seq, Ref, Pelvis, T);
		}
		Fwd = Fwd.GetSafeNormal2D();
		if (Fwd.IsNearlyZero())
		{
			return FTransform::Identity;
		}
		const float YawDeg = 90.f - FMath::RadiansToDegrees(FMath::Atan2(float(Fwd.Y), float(Fwd.X)));
		const FQuat Rot(FVector::UpVector, FMath::DegreesToRadians(YawDeg));
		const FVector PelRot = Rot.RotateVector(Pel / N);
		return FTransform(Rot, FVector(-PelRot.X, -PelRot.Y, 0.f));
	}

	// Release = shooting hand at its highest point (arm extended), a touch earlier
	float FindShotRelease(const UAnimSequence* Seq)
	{
		const FReferenceSkeleton& Ref = Seq->GetSkeleton()->GetReferenceSkeleton();
		const int32 Bone = FindPalmBone(Ref, 1);
		const float Len = Seq->GetPlayLength();
		float Best = Len * 0.5f, BestZ = -1e9f;
		for (float T = 0.f; T < Len * 0.85f; T += 1.f / 60.f)
		{
			const float Zt = Bone != INDEX_NONE ? float(ClipBoneCS(Seq, Ref, Bone, T).Z) : 0.f;
			if (Zt > BestZ) { BestZ = Zt; Best = T; }
		}
		return FMath::Max(Best - 0.03f, 0.05f);
	}

	// Ball between two hand contacts: down to the floor, bounce (restitution ~0.78), up into the next hand.
	FVector BounceBall(const FVector& P0, const FVector& P1, float S, float D, float FloorZ)
	{
		const float G = 980.f, E = 0.78f, R = BBBallDims::Radius;
		D = FMath::Max(D, 0.05f);
		S = FMath::Clamp(S, 0.f, D);
		const float H0 = FMath::Max(float(P0.Z) - FloorZ - R, 1.f);
		const float H1 = FMath::Max(float(P1.Z) - FloorZ - R, 1.f);
		auto Miss = [&](float Tb)
		{
			const float V0 = (H0 - 0.5f * G * Tb * Tb) / Tb;
			const float Tu = D - Tb;
			return E * (V0 + G * Tb) * Tu - 0.5f * G * Tu * Tu - H1;
		};
		float Lo = 0.02f * D, Hi = FMath::Min(0.98f * D, FMath::Sqrt(2.f * H0 / G)); // V0 >= 0
		float Tb = 0.4f * D;
		if (Hi > Lo)
		{
			float FLo = Miss(Lo), FHi = Miss(Hi);
			if (FLo * FHi <= 0.f)
			{
				for (int32 It = 0; It < 30; ++It)
				{
					const float Mid = 0.5f * (Lo + Hi);
					const float FM = Miss(Mid);
					if (FLo * FM <= 0.f) { Hi = Mid; FHi = FM; } else { Lo = Mid; FLo = FM; }
				}
				Tb = 0.5f * (Lo + Hi);
			}
			else
			{
				Tb = FMath::Abs(FLo) < FMath::Abs(FHi) ? Lo : Hi;
			}
		}
		float Z;
		if (S < Tb)
		{
			const float V0 = (H0 - 0.5f * G * Tb * Tb) / Tb;
			Z = H0 - V0 * S - 0.5f * G * S * S;
		}
		else
		{
			const float Tu = FMath::Max(D - Tb, 0.01f);
			const float Vu = (H1 + 0.5f * G * Tu * Tu) / Tu; // arrives exactly in the next hand
			const float U = S - Tb;
			Z = Vu * U - 0.5f * G * U * U;
		}
		const FVector XY = FMath::Lerp(P0, P1, S / D);
		return FVector(XY.X, XY.Y, FloorZ + R + FMath::Max(Z, 0.f));
	}
}

void ABBShooter::SetupMocap()
{
	auto Anim = [](const TCHAR* Path) { return LoadObject<UAnimSequence>(nullptr, Path, nullptr, LOAD_NoWarn | LOAD_Quiet); };
	McDribble = Anim(TEXT("/Game/Mocap/Basketball/MC_Stationary_Dribble.MC_Stationary_Dribble"));
	McShot = Anim(TEXT("/Game/Mocap/Basketball/MC_Mid_Range_Jump_Shot.MC_Mid_Range_Jump_Shot"));
	if (!McDribble || !McShot)
	{
		UE_LOG(LogTemp, Warning, TEXT("[Basketball3K] Mocap clips not found in /Game/Mocap/Basketball (run Tools/unreal/import_mocap.py), using procedural arms"));
		return;
	}
	DribbleFix = ComputeClipFix(McDribble, 0.f, McDribble->GetPlayLength());
	DribbleContacts = FindContacts(McDribble);
	McShotRelease = FindShotRelease(McShot);
	McShotStart = FMath::Max(0.f, McShotRelease - 1.1f); // gather + rise + release, skip the clip's lead-in
	ShotFix = ComputeClipFix(McShot, McShotStart, McShotRelease);
	if (UBBAnimInstance* AI = Cast<UBBAnimInstance>(Body->GetAnimInstance()))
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

FVector ABBShooter::PalmWorld(int32 Hand) const
{
	for (const TCHAR* N : PalmBoneNames[Hand])
	{
		if (Body->GetBoneIndex(FName(N)) != INDEX_NONE)
		{
			return Body->GetBoneLocation(FName(N));
		}
	}
	return Body->GetComponentLocation() + FVector(0.f, 0.f, 100.f);
}

FVector ABBShooter::ShotHoldBallWorld() const
{
	// Two hands on the sides of the ball -> between the palms; shooting hand under the ball -> above the right palm
	const FVector L = PalmWorld(0), Rp = PalmWorld(1);
	const float R = BBBallDims::Radius;
	const float Apart = FMath::SmoothStep(2.f * R + 6.f, 2.f * R + 22.f, float(FVector::Dist(L, Rp)));
	return FMath::Lerp((L + Rp) * 0.5f, Rp + FVector(0.f, 0.f, R + 2.f), Apart);
}

void ABBShooter::UpdateMocap(float Dt)
{
	if (!bMocap || !Ball)
	{
		return;
	}
	UBBAnimInstance* AI = Cast<UBBAnimInstance>(Body->GetAnimInstance());
	if (!AI)
	{
		return;
	}

	// Dribble clip runs a bit faster when running; its time drives both the upper body and the ball
	const float K = FMath::Clamp(float(MoveVelocity.Size2D()) / FMath::Max(MoveSpeed, 1.f), 0.f, 1.f);
	const float Len = McDribble->GetPlayLength();
	DribbleClipTime = FMath::Fmod(DribbleClipTime + Dt * FMath::Lerp(1.f, 1.25f, K), Len);
	const bool bDribbling = bBallHeld && State == EBBShotState::Ready && AnimTime < 0.f;
	AI->SetUpper(McDribble, DribbleClipTime, bDribbling ? 1.f : 0.f);

	if (!bBallHeld)
	{
		bMocapPrevHeld = false;
		bHaveContactBall = false;
		return;
	}

	const bool bShooting = AnimTime >= 0.f;
	if (!bMocapPrevHeld)
	{
		// Ball comes back into the hands (after a shot): blend from where it is
		BallFromWorld = Ball->GetActorLocation();
		BallFromAlpha = 0.f;
	}
	bMocapPrevHeld = true;

	const float R = BBBallDims::Radius;
	const FVector Down(0.f, 0.f, R + 2.5f);
	FVector Target;
	if (bShooting)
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
		const FBBContact* In = nullptr;
		for (const FBBContact& C : DribbleContacts)
		{
			if (T >= C.Start && T <= C.End) { In = &C; break; }
		}
		if (In)
		{
			Target = PalmWorld(In->Hand) - Down;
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
			Target = BounceBall(P0, P1, T - PrevEnd, NextStart - PrevEnd, float(GetActorLocation().Z));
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

bool ABBShooter::ResolveWorldRefs()
{
	if (!Hoop)
	{
		for (TActorIterator<ABBHoop> It(GetWorld()); It; ++It)
		{
			Hoop = *It;
			PlaceAtSpot();
			break;
		}
	}
	return Hoop && Ball;
}

void ABBShooter::PlaceAtSpot()
{
	if (!Hoop)
	{
		return;
	}
	FVector Fwd = Hoop->GetActorForwardVector();
	Fwd.Z = 0.f;
	Fwd.Normalize();
	const FVector Rim = Hoop->GetRimCenter();
	const FVector Pos(Rim.X + Fwd.X * ShotDistance, Rim.Y + Fwd.Y * ShotDistance, Hoop->GetActorLocation().Z);
	SetActorLocationAndRotation(Pos, (-Fwd).Rotation());
	MoveVelocity = FVector::ZeroVector;
	CurrentDistance = ShotDistance;
}

float ABBShooter::GetMeter() const
{
	if (State != EBBShotState::Ready)
	{
		return LockedMeter;
	}
	const float Phase = FMath::Fmod(MeterClock * MeterSpeed, 2.f);
	return Phase <= 1.f ? Phase : 2.f - Phase;
}

float ABBShooter::GetMessageAge() const
{
	return GetWorld() ? GetWorld()->GetTimeSeconds() - MessageWorldTime : 100.f;
}

void ABBShooter::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	if (!ResolveWorldRefs())
	{
		return;
	}

	IdleClock += DeltaSeconds;
	if (State == EBBShotState::Ready)
	{
		MeterClock += DeltaSeconds;
	}

	HandleInput();
	UpdateMovement(DeltaSeconds, MoveInput);
	UpdateDribble(DeltaSeconds);
	UpdateShot(DeltaSeconds);
	UpdatePose(DeltaSeconds);
	UpdateMocap(DeltaSeconds);
	UpdateCamera();
}

void ABBShooter::HandleInput()
{
	MoveInput = FVector2D::ZeroVector;
	APlayerController* PC = Cast<APlayerController>(GetController());
	if (!PC)
	{
		return;
	}

	auto Pressed = [PC](std::initializer_list<FKey> Keys)
	{
		for (const FKey& K : Keys)
		{
			if (PC->WasInputKeyJustPressed(K)) return true;
		}
		return false;
	};
	auto Down = [PC](const FKey& K) { return PC->IsInputKeyDown(K) ? 1.f : 0.f; };

	if (Pressed({ EKeys::R, EKeys::Gamepad_Special_Right }))
	{
		ResetGame();
		return;
	}

	// --- Move: left stick (Y up = towards the hoop), keyboard WASD as a fallback ---
	FVector2D Pad(PC->GetInputAnalogKeyState(EKeys::Gamepad_LeftY), PC->GetInputAnalogKeyState(EKeys::Gamepad_LeftX));
	const float PadLen = Pad.Size();
	if (PadLen > StickDeadZone)
	{
		// Radial dead zone, rescaled so walking speed starts at 0
		Pad = Pad / PadLen * FMath::Min((PadLen - StickDeadZone) / (1.f - StickDeadZone), 1.f);
		bGamepadActive = true;
	}
	else
	{
		Pad = FVector2D::ZeroVector;
	}
	FVector2D Keys(Down(EKeys::W) - Down(EKeys::S), Down(EKeys::D) - Down(EKeys::A));
	if (!Keys.IsNearlyZero())
	{
		Keys.Normalize();
		bGamepadActive = false;
	}
	MoveInput = Pad + Keys;
	if (MoveInput.SizeSquared() > 1.f)
	{
		MoveInput.Normalize();
	}

	// --- Crossover: right stick flick to the side of the free hand (re-armed when the stick returns) ---
	const float RX = PC->GetInputAnalogKeyState(EKeys::Gamepad_RightX);
	bool bCrossInput = false;
	if (FMath::Abs(RX) < 0.3f)
	{
		bRightStickArmed = true;
	}
	else if (bRightStickArmed && FMath::Abs(RX) > FlickThreshold)
	{
		bRightStickArmed = false;
		bGamepadActive = true;
		bCrossInput = FMath::Sign(RX) != FMath::Sign(DribbleSide); // flick towards the other hand
	}
	if (Pressed({ EKeys::Q, EKeys::Gamepad_LeftShoulder, EKeys::Gamepad_RightShoulder }))
	{
		bCrossInput = true;
	}

	if (State != EBBShotState::Ready)
	{
		return;
	}

	if (bCrossInput && !bCrossover)
	{
		bCrossRequested = true;
	}

	if (Pressed({ EKeys::SpaceBar, EKeys::Gamepad_FaceButton_Left, EKeys::Gamepad_FaceButton_Bottom }))
	{
		if (Pressed({ EKeys::Gamepad_FaceButton_Left, EKeys::Gamepad_FaceButton_Bottom }))
		{
			bGamepadActive = true;
		}
		StartShot();
	}
}

void ABBShooter::UpdateMovement(float Dt, const FVector2D& Stick)
{
	// Feet stay planted from the shot start until the landing animation ends
	const bool bCanMove = AnimTime < 0.f && State != EBBShotState::Shooting;
	const FVector Fwd = GetActorForwardVector().GetSafeNormal2D();
	const FVector Right = FVector::CrossProduct(FVector::UpVector, Fwd);
	const FVector Desired = bCanMove ? (Fwd * Stick.X + Right * Stick.Y) * MoveSpeed : FVector::ZeroVector;
	MoveVelocity = FMath::VInterpTo(MoveVelocity, Desired, Dt, bCanMove ? 12.f : 14.f);

	const FVector Rim = Hoop->GetRimCenter();
	const FVector Origin = Hoop->GetActorLocation();
	FVector Pos = GetActorLocation() + MoveVelocity * Dt;

	// Stay on our half of the court (hoop at Origin, court along its forward axis) and out from under the rim
	const FVector HoopFwd = Hoop->GetActorForwardVector().GetSafeNormal2D();
	const FVector HoopRight = FVector::CrossProduct(FVector::UpVector, HoopFwd);
	const FVector Rel = Pos - Origin;
	const float Along = FMath::Clamp(float(FVector::DotProduct(Rel, HoopFwd)), -120.f, 1200.f);
	const float Side = FMath::Clamp(float(FVector::DotProduct(Rel, HoopRight)), -720.f, 720.f);
	Pos = Origin + HoopFwd * Along + HoopRight * Side;
	FVector FromRim = (Pos - Rim) * FVector(1.f, 1.f, 0.f);
	if (FromRim.Size() < 90.f)
	{
		FromRim = FromRim.IsNearlyZero() ? HoopFwd * 90.f : FromRim.GetSafeNormal() * 90.f;
		Pos = FVector(Rim.X + FromRim.X, Rim.Y + FromRim.Y, Pos.Z);
	}
	Pos.Z = Origin.Z;

	// Always square up to the rim: the camera stays behind the player and the shot needs no aiming
	const FRotator Face(0.f, (Rim - Pos).Rotation().Yaw, 0.f);
	SetActorLocationAndRotation(Pos, Face);
	CurrentDistance = FVector::Dist2D(Pos, Rim);

	// Procedural gait: feet swing along the local velocity, phase advances with the distance travelled
	const FVector LocalVel = GetActorTransform().InverseTransformVectorNoScale(MoveVelocity);
	const float Speed = LocalVel.Size2D();
	const float K = FMath::Clamp(Speed / FMath::Max(MoveSpeed, 1.f), 0.f, 1.f);
	const float Stride = 45.f + 45.f * K;
	GaitPhase += Dt * PI * Speed / Stride;
	const FVector Dir = LocalVel.GetSafeNormal2D();
	for (int32 i = 0; i < 2; ++i)
	{
		const float Ph = GaitPhase + i * PI;
		FootOffset[i] = Dir * (0.5f * Stride * FMath::Sin(Ph) * K);
		FootOffset[i].Z = 9.f * FMath::Min(K * 3.f, 1.f) * FMath::Max(0.f, FMath::Cos(Ph));
	}
}

void ABBShooter::UpdateDribble(float Dt)
{
	if (!(State == EBBShotState::Ready && bBallHeld))
	{
		return;
	}
	if (bCrossover)
	{
		CrossU += Dt / FMath::Max(CrossoverTime, 0.05f);
		if (CrossU >= 1.f)
		{
			bCrossover = false;
			DribbleSide = -DribbleSide;
			DribbleU = CrossU - 1.f;
		}
		return;
	}

	const float K = FMath::Clamp(float(MoveVelocity.Size2D()) / FMath::Max(MoveSpeed, 1.f), 0.f, 1.f);
	float Rate = 1.f / FMath::Lerp(DribblePeriodStand, DribblePeriodRun, K);
	if (K > 0.25f)
	{
		// Lock the rhythm to the feet: one bounce per stride (every second step), softly pulled into phase
		float Diff = FMath::Frac(GaitPhase / (2.f * PI)) - DribbleU;
		Diff -= FMath::RoundToFloat(Diff);
		Rate += 1.5f * Diff * K;
	}
	DribbleU += Dt * FMath::Max(Rate, 0.5f);
	if (DribbleU >= 1.f)
	{
		DribbleU -= 1.f;
		// A crossover starts at the release: the ball leaves the fingertips towards the other hand
		if (bCrossRequested)
		{
			bCrossRequested = false;
			bCrossover = true;
			CrossU = DribbleU;
			DribbleU = 0.f;
			// Sideways burst towards the new ball hand
			const FVector Right = FVector::CrossProduct(FVector::UpVector, GetActorForwardVector().GetSafeNormal2D());
			MoveVelocity += Right * (-DribbleSide) * CrossoverCut;
		}
	}
}

void ABBShooter::StartShot()
{
	if (bMocap)
	{
		if (UBBAnimInstance* AI = Cast<UBBAnimInstance>(Body->GetAnimInstance()))
		{
			AI->PlayAction(McShot, 0.2f, 0.35f, 1.f, McShotStart);
		}
		ShotReleaseAt = McShotRelease - McShotStart;
		ShotEndAt = FMath::Min(McShot->GetPlayLength() - McShotStart, ShotReleaseAt + 1.3f);
	}
	LockedMeter = GetMeter();
	State = EBBShotState::Shooting;
	AnimTime = 0.f;
}

void ABBShooter::ReleaseBall()
{
	const FVector P = Ball->GetActorLocation();
	const FVector Target = Hoop->GetRimCenter();
	const float G = FMath::Abs(GetWorld()->GetGravityZ());

	FVector DirH = (Target - P).GetSafeNormal2D();
	const float D = FVector::Dist2D(Target, P);
	const float H = Target.Z - P.Z;

	// Ballistic speed that passes through the rim center at the chosen launch angle
	float Theta = FMath::DegreesToRadians(LaunchAngleDeg);
	float Denom = 2.f * FMath::Square(FMath::Cos(Theta)) * (D * FMath::Tan(Theta) - H);
	while (Denom <= 1.f && Theta < FMath::DegreesToRadians(80.f))
	{
		Theta += FMath::DegreesToRadians(2.f);
		Denom = 2.f * FMath::Square(FMath::Cos(Theta)) * (D * FMath::Tan(Theta) - H);
	}
	const float Speed = FMath::Sqrt(G * D * D / FMath::Max(Denom, 1.f));

	// Timing error -> speed error (too early = short, too late = long), plus a little hand shake
	const float SpeedFactor = 1.f + (LockedMeter - SweetSpot) * SpeedErrorScale;
	DirH = DirH.RotateAngleAxis(FMath::FRandRange(-RandomYawErrorDeg, RandomYawErrorDeg), FVector::UpVector);

	const FVector Velocity = (DirH * FMath::Cos(Theta) + FVector::UpVector * FMath::Sin(Theta)) * Speed * SpeedFactor;
	const FVector Backspin = FVector::CrossProduct(DirH, FVector::UpVector) * BackspinDegPerSec;

	Ball->Launch(Velocity, Backspin);

	bBallHeld = false;
	State = EBBShotState::InFlight;
	FlightTime = 0.f;
	bMadeThisShot = false;
	PrevBallZ = P.Z;
}

void ABBShooter::UpdateShot(float Dt)
{
	if (AnimTime >= 0.f)
	{
		AnimTime += Dt;
		if (State == EBBShotState::Shooting && AnimTime >= ShotReleaseAt)
		{
			ReleaseBall();
		}
		if (AnimTime > ShotEndAt)
		{
			AnimTime = -1.f;
			if (bMocap)
			{
				if (UBBAnimInstance* AI = Cast<UBBAnimInstance>(Body->GetAnimInstance()))
				{
					AI->StopAction(0.35f);
				}
			}
		}
	}

	if (State == EBBShotState::InFlight)
	{
		FlightTime += Dt;
		const FVector Pos = Ball->GetActorLocation();
		const FVector Rim = Hoop->GetRimCenter();

		// Made = ball center crosses the rim plane downwards inside the ring
		if (!bMadeThisShot && PrevBallZ >= Rim.Z && Pos.Z < Rim.Z && FVector::Dist2D(Pos, Rim) < BBHoopDims::RimInnerRadius)
		{
			bMadeThisShot = true;
			MadeTime = FlightTime;
		}
		PrevBallZ = Pos.Z;

		const bool bDone = FlightTime > 6.f
			|| (bMadeThisShot ? (FlightTime - MadeTime > 0.8f) : (FlightTime > 1.0f && Pos.Z < 40.f));
		if (bDone)
		{
			FinishAttempt(bMadeThisShot);
		}
	}
	else if (State == EBBShotState::Result)
	{
		ResultTimer -= Dt;
		if (ResultTimer <= 0.f)
		{
			if (Attempts >= MaxAttempts)
			{
				State = EBBShotState::GameOver;
			}
			else
			{
				State = EBBShotState::Ready;
				bBallHeld = true;
				MeterClock = 0.f;
				DribbleU = 0.f;
				bCrossover = bCrossRequested = false;
			}
		}
	}
}

void ABBShooter::FinishAttempt(bool bWasMade)
{
	++Attempts;
	if (bWasMade)
	{
		++Made;
	}
	History.Add(bWasMade);

	const bool bTouched = Ball->HasTouchedHoop();
	Message = bWasMade ? (bTouched ? TEXT("SCORE!") : TEXT("SWISH!")) : (bTouched ? TEXT("MISS") : TEXT("AIRBALL"));
	MessageWorldTime = GetWorld()->GetTimeSeconds();

	State = EBBShotState::Result;
	ResultTimer = 1.2f;
}

void ABBShooter::ResetGame()
{
	Attempts = 0;
	Made = 0;
	History.Reset();
	State = EBBShotState::Ready;
	bBallHeld = true;
	AnimTime = -1.f;
	MeterClock = 0.f;
	Message.Reset();
	MessageWorldTime = -100.f;
	DribbleU = 0.f;
	DribbleSide = 1.f;
	bCrossover = bCrossRequested = false;
	PlaceAtSpot();
}

FBBPose ABBShooter::ShotPose(float T) const
{
	// Keys are tuned so the ball never stops between the dip and the release (one fluid motion),
	// the ball leaves the fingertips just before the apex of the jump, and the wrist snaps into a gooseneck.
	static const TArray<FAnimKey> PelvisK = {
		{ 0.f, -2.f }, { 0.16f, -15.f }, { 0.38f, -5.f }, { 0.46f, 5.f }, { 0.60f, 24.f },
		{ 0.76f, 5.f }, { 0.88f, -10.f }, { 1.15f, -1.f }, { AnimEnd, -2.f } };
	static const TArray<FAnimKey> FootK = { { 0.f, 0.f }, { 0.45f, 0.f }, { 0.60f, 19.f }, { 0.76f, 0.f } };
	static const TArray<FAnimKey> HeelK = { { 0.f, 0.f }, { 0.36f, 0.f }, { 0.45f, 8.f }, { 0.60f, 3.f }, { 0.76f, 0.f } };
	static const TArray<FAnimKey> LeanK = {
		{ 0.f, 2.f }, { 0.16f, 12.f }, { 0.38f, 5.f }, { 0.56f, -2.f }, { 0.76f, 3.f }, { 0.88f, 9.f }, { 1.2f, 2.f } };

	static const TArray<FAnimKey> RWristK = {
		{ 0.f, HoldWrist },
		{ 0.16f, FVector(22.f, 15.f, -2.f) },   // dip: ball sinks to the hips with the knees
		{ 0.38f, FVector(24.f, 10.f, 66.f) },   // set point: ball above the forehead, elbow under the ball
		{ ReleaseTime, FVector(21.f, 14.f, 95.f) }, // release: arm extending, still accelerating
		{ 0.64f, FVector(24.f, 14.f, 103.f) },  // follow-through: reach into the rim
		{ 1.0f, FVector(24.f, 14.f, 100.f) },   // hold the follow-through
		{ AnimEnd, HandRest } };
	static const TArray<FAnimKey> RAngleK = {
		{ 0.f, 20.f }, { 0.16f, 20.f }, { 0.38f, 150.f }, { 0.50f, 145.f }, // wrist cocked, ball on the palm
		{ ReleaseTime, 125.f }, { 0.68f, -45.f },                            // ball rolls off the fingertips -> flick -> gooseneck
		{ 1.0f, -45.f }, { AnimEnd, -90.f } };
	static const TArray<FAnimKey> RRollK = { { 0.f, 0.f }, { 0.16f, 0.f }, { 0.38f, 1.f }, { 1.0f, 1.f }, { AnimEnd, 0.f } };

	static const TArray<FAnimKey> LAngleK = {
		{ 0.f, 20.f }, { 0.16f, 20.f }, { 0.38f, 75.f }, { ReleaseTime, 80.f }, { 0.70f, 60.f }, { 1.0f, 50.f }, { AnimEnd, -90.f } };
	static const TArray<FAnimKey> LOnBallK = { { 0.f, 1.f }, { 0.48f, 1.f }, { 0.58f, 0.f } }; // guide hand comes off first
	static const TArray<FAnimKey> LFreeK = {
		{ 0.f, FVector(HoldWrist.X, -HoldWrist.Y, HoldWrist.Z) },
		{ 0.48f, FVector(14.f, -8.f, 80.f) },
		{ 0.62f, FVector(14.f, -18.f, 90.f) },  // guide hand peels off to the side, does not push the ball
		{ 1.0f, FVector(12.f, -20.f, 86.f) },
		{ AnimEnd, FVector(HandRest.X, -HandRest.Y, HandRest.Z) } };

	FBBPose P;
	P.Pelvis = SplineF(PelvisK, T);
	P.FootLift = SplineF(FootK, T);
	P.HeelLift = SplineF(HeelK, T);
	P.Lean = SplineF(LeanK, T);
	P.RWrist = Spline(RWristK, T);
	P.RAngle = SplineF(RAngleK, T);
	P.RRoll = SplineF(RRollK, T);
	P.LAngle = SplineF(LAngleK, T);
	P.LOnBall = SplineF(LOnBallK, T);
	P.LWrist = Spline(LFreeK, T);
	return P;
}

FBBPose ABBShooter::IdlePose() const
{
	FBBPose P;
	const float Breath = FMath::Sin(IdleClock * 2.5f);
	P.Pelvis = -2.f + 1.5f * Breath;
	P.Lean = 2.f;
	if (bBallHeld)
	{
		P.RWrist = HoldWrist + FVector(0.f, 0.f, FMath::Sin(IdleClock * 2.5f + 0.6f) * 1.5f);
		P.RAngle = P.LAngle = 20.f;
		P.RRoll = 0.f;
		P.LOnBall = 1.f;
	}
	else
	{
		P.RWrist = HandRest;
		P.RAngle = P.LAngle = -90.f;
		P.RRoll = 0.f;
		P.LOnBall = 0.f;
	}
	P.LWrist = FVector(HandRest.X, -HandRest.Y, HandRest.Z);
	return P;
}

FBBPose ABBShooter::DribblePose(FVector& OutBallLocal) const
{
	// Ball path in actor-local space (origin on the floor)
	const FVector LocalVel = GetActorTransform().InverseTransformVectorNoScale(MoveVelocity);
	const float K = FMath::Clamp(float(LocalVel.Size2D()) / FMath::Max(MoveSpeed, 1.f), 0.f, 1.f);
	const float S = DribbleSide;
	const float R = BBBallDims::Radius;
	const float TopZ = FMath::Lerp(60.f, 72.f, K);  // low protective dribble standing, waist-high speed dribble
	const float Drop = TopZ - R;
	const float SpotX = 28.f + FMath::Clamp(float(LocalVel.X) * 0.05f, -6.f, 20.f); // ball pushed ahead when running
	const float SpotY = 30.f;

	const FDribbleSample D = SampleDribble(bCrossover ? CrossU : DribbleU);
	FVector BallL(SpotX, S * SpotY, R + Drop * D.Ball);
	if (bCrossover)
	{
		// Constant sideways speed during the flight -> V-shaped bounce in front of the body, caught by the other hand
		const float Across = D.bInHand ? 1.f : D.Flight;
		BallL.X = SpotX + 10.f * FMath::Sin(PI * Across);
		BallL.Y = S * SpotY * (1.f - 2.f * Across);
	}
	OutBallLocal = BallL;

	FBBPose P;
	P.Pelvis = -12.f - 3.f * K * FMath::Abs(FMath::Sin(GaitPhase)) - (bCrossover ? 6.f * FMath::Sin(PI * D.Flight) : 0.f);
	P.Lean = 14.f + 6.f * K;
	P.Sway = 4.f * (bCrossover ? S * (1.f - 2.f * FMath::SmoothStep(0.f, 1.f, D.Flight)) : S); // body goes with the ball
	P.Stance = 6.f;
	P.Dribble = 1.f;
	P.LOnBall = 0.f;

	const FVector Pelvis(0.f, 0.f, PelvisHeight + P.Pelvis);
	for (int32 Side = 0; Side < 2; ++Side)
	{
		const float H = Side == 0 ? 1.f : -1.f;
		float Wt; // 1 = this hand handles the ball, 0 = guard position
		if (bCrossover)
		{
			Wt = H == S ? 1.f - FMath::SmoothStep(0.f, 0.35f, D.Flight) : (D.bInHand ? 1.f : FMath::SmoothStep(0.4f, 0.85f, D.Flight));
		}
		else
		{
			Wt = H == S ? 1.f : 0.f;
		}

		// Dribbling hand: on top of the ball while in contact, otherwise above its spot (follows the push, meets the ball)
		const FVector Contact = D.bInHand
			? FVector(BallL.X, BallL.Y, BallL.Z + R)
			: FVector(SpotX, H * SpotY, R + Drop * D.Hand + R);
		const FVector Guard(24.f, H * 30.f, Pelvis.Z + 10.f); // off arm up, protecting the ball
		const FVector HandPt = FMath::Lerp(Guard, Contact, Wt);

		const float Angle = FMath::Lerp(70.f, -10.f + D.Wrist, Wt); // fingers forward, palm down, wrist flexes on the push
		FVector DirT, PalmT;
		HandFrame(Angle, FVector(0.f, -H, 0.f), Wt, DirT, PalmT);
		const FVector WristL = HandPt - Lean(DirT, P.Lean) * PalmCenter - Lean(PalmT, P.Lean) * HandThick;
		const FVector WristT = Lean(WristL - Pelvis - FVector(0.f, P.Sway, 0.f), -P.Lean);
		if (H > 0.f)
		{
			P.RWrist = WristT;
			P.RAngle = Angle;
			P.RRoll = Wt;
		}
		else
		{
			P.LWrist = WristT;
			P.LAngle = Angle;
			P.LRoll = Wt;
		}
	}
	return P;
}

void ABBShooter::UpdatePose(float Dt)
{
	// --- 1. Pose from the active source, cross-faded when the source changes ---
	// 1 = shot, 2 = dribbling, 3 = no ball
	const int32 Source = AnimTime >= 0.f ? 1 : (bBallHeld ? 2 : 3);
	FVector DribbleBall = FVector::ZeroVector;
	const FBBPose Target = Source == 1 ? ShotPose(AnimTime) : (Source == 2 ? DribblePose(DribbleBall) : IdlePose());
	if (Source != PoseSource)
	{
		const bool bFirst = PoseSource < 0;
		BlendFrom = bFirst ? Target : LastPose;
		// Ball comes from where it was: the last held spot, or the floor after a shot (a "pass back")
		BallBlendFrom = (bLastBallHeld || !Ball) ? LastBallLocal : GetActorTransform().InverseTransformPosition(Ball->GetActorLocation());
		BlendAlpha = bFirst ? 1.f : 0.f;
		PoseSource = Source;
	}
	BlendAlpha = FMath::Min(BlendAlpha + Dt / FMath::Max(PoseBlendTime, 0.01f), 1.f);
	const float Alpha = FMath::SmoothStep(0.f, 1.f, BlendAlpha);

	const FBBPose P = FBBPose::Blend(BlendFrom, Target, Alpha);
	LastPose = P;

	// --- 2. Hands and ball in the torso frame ---
	FVector RDir, RPalm, LDir, LPalm;
	HandFrame(P.RAngle, FVector(0.f, -1.f, 0.f), P.RRoll, RDir, RPalm);
	HandFrame(P.LAngle, FVector(0.f, 1.f, 0.f), P.LRoll, LDir, LPalm);
	const FVector BallT = BallOnHand(P.RWrist, RDir, RPalm);
	const FVector LOnBall = BallT - LPalm * (BBBallDims::Radius + HandThick) - LDir * PalmCenter;
	const FVector LWristT = FMath::Lerp(P.LWrist, LOnBall, FMath::Clamp(P.LOnBall, 0.f, 1.f));

	// --- 3. Skeleton points (actor local) ---
	const FVector Pelvis(0.f, 0.f, PelvisHeight + P.Pelvis);
	auto Up = [&Pelvis, &P](const FVector& TorsoRel) { return Pelvis + FVector(0.f, P.Sway, 0.f) + Lean(TorsoRel, P.Lean); };
	const FVector Neck = Up(FVector(3.f, 0.f, 52.f));
	const FVector HeadC = Up(FVector(5.f, 0.f, 69.f));
	const FVector BallLocal = FMath::Lerp(BallBlendFrom, Source == 2 ? DribbleBall : Up(BallT), Alpha);
	LastBallLocal = BallLocal;
	bLastBallHeld = bBallHeld;

	const FTransform& X = GetActorTransform();
	auto W = [&X](const FVector& L) { return X.TransformPosition(L); };
	auto WD = [&X](const FVector& L) { return X.TransformVectorNoScale(L); };
	const FVector Fwd = X.GetUnitAxis(EAxis::X);
	const FVector WorldUp = X.GetUnitAxis(EAxis::Z);

	if (bBallHeld && Ball && !bMocap)
	{
		const FVector BallW = W(BallLocal);
		if (Source != 2 || BlendAlpha <= 0.f)
		{
			BallSpin = Ball->GetActorQuat();
		}
		else if (Dt > KINDA_SMALL_NUMBER)
		{
			// Rolls with its horizontal motion (topspin when pushed ahead), plus fingertip backspin on the push
			const FVector VH = (BallW - PrevBallWorld) * FVector(1.f, 1.f, 0.f) / Dt;
			FVector Omega = FVector::CrossProduct(FVector::UpVector, VH) / BBBallDims::Radius;
			Omega += X.GetUnitAxis(EAxis::Y) * (-4.f);
			const float Rad = Omega.Size() * Dt;
			if (Rad > KINDA_SMALL_NUMBER && Rad < 1.f)
			{
				BallSpin = (FQuat(Omega.GetSafeNormal(), Rad) * BallSpin).GetNormalized();
			}
			Ball->SetActorRotation(BallSpin, ETeleportType::TeleportPhysics);
		}
		Ball->Hold(BallW);
		PrevBallWorld = BallW;
	}

	FVector WristOut[2], ElbowOut[2];
	for (int32 Side = 0; Side < 2; ++Side)
	{
		const float S = Side == 0 ? -1.f : 1.f; // left = -Y
		const bool bRight = Side == 1;

		// Arm: the shooting elbow stays under the ball and points at the rim, the guide elbow points out
		const FVector Shoulder = Up(FVector(3.f, 20.f * S, 48.f));
		const FVector WristTarget = Up(bRight ? P.RWrist : LWristT);
		const FVector ShotPole = bRight ? FVector(0.35f, 0.3f, -1.f) : FVector(-0.1f, -1.f, -0.5f);
		const FVector DribblePole(-0.6f, 0.6f * S, -0.4f); // elbows back and out
		const FVector Pole = Lean(FMath::Lerp(ShotPole, DribblePole, P.Dribble), P.Lean);
		FVector Wrist;
		const FVector Elbow = SolveTwoBone(Shoulder, WristTarget, Pole, UpperArmLen, ForeArmLen, Wrist);
		WristOut[Side] = WristTarget;
		ElbowOut[Side] = Elbow + (Elbow - (Shoulder + WristTarget) * 0.5f) * 2.f; // pole target pushed out past the elbow

		const FVector HandDir = Lean(bRight ? RDir : LDir, P.Lean);
		const FVector PalmN = Lean(bRight ? RPalm : LPalm, P.Lean);

		BB::PlaceSphere(Parts[bRight ? P_ShoulderR : P_ShoulderL], W(Shoulder), 7.f);
		BB::PlaceSegment(Parts[bRight ? P_UpperArmR : P_UpperArmL], W(Shoulder), W(Elbow), 5.5f, 5.5f, Fwd);
		BB::PlaceSphere(Parts[bRight ? P_ElbowR : P_ElbowL], W(Elbow), 4.9f);
		BB::PlaceSegment(Parts[bRight ? P_ForeArmR : P_ForeArmL], W(Elbow), W(Wrist), 4.6f, 3.8f, Fwd);
		BB::PlaceSegment(Parts[bRight ? P_HandR : P_HandL], W(Wrist - HandDir * 1.5f), W(Wrist + HandDir * HandLen),
			HandThick, 4.8f, WD(PalmN));

		// Leg (knees bend forward); heels rise before take-off, toes leave the floor last
		const FVector Hip = Pelvis + FVector(0.f, 11.f * S, -4.f);
		const FVector& Step = FootOffset[Side];
		const FVector Ankle(Step.X, (14.f + P.Stance) * S + Step.Y, 9.f + P.FootLift + P.HeelLift + Step.Z);
		FVector AnkleReached;
		const FVector Knee = SolveTwoBone(Hip, Ankle, FVector(1.f, 0.f, 0.1f), ThighLen, ShinLen, AnkleReached);
		const FVector Toe(18.f + Step.X, Ankle.Y, 4.f + P.FootLift + Step.Z + (AnkleReached.Z - Ankle.Z));

		BB::PlaceSegment(Parts[bRight ? P_ThighR : P_ThighL], W(Hip), W(Knee), 8.f, 8.f, Fwd);
		BB::PlaceSphere(Parts[bRight ? P_KneeR : P_KneeL], W(Knee), 6.2f);
		BB::PlaceSegment(Parts[bRight ? P_ShinR : P_ShinL], W(Knee), W(AnkleReached), 5.8f, 5.f, Fwd);
		const FVector Heel = AnkleReached + FVector(-6.f, 0.f, -5.f);
		const FVector FootUp = FVector::CrossProduct(Toe - Heel, FVector(0.f, 1.f, 0.f)).GetSafeNormal();
		BB::PlaceSegment(Parts[bRight ? P_FootR : P_FootL], W(Heel), W(Toe), 4.f, 5.5f, FootUp.IsNearlyZero() ? WorldUp : WD(FootUp));
	}

	BB::PlaceSegment(Parts[P_Hips], W(Pelvis + FVector(0.f, -16.f, -2.f)), W(Pelvis + FVector(0.f, 16.f, -2.f)), 11.f, 11.f, Fwd);
	BB::PlaceSegment(Parts[P_Torso], W(Pelvis), W(Neck), 12.f, 19.f, Fwd);
	BB::PlaceSegment(Parts[P_Neck], W(Neck - (Neck - Pelvis).GetSafeNormal() * 3.f), W(HeadC), 5.f, 5.f, Fwd);
	BB::PlaceSphere(Parts[P_Head], W(HeadC), 11.f);

	if (bSkeletal)
	{
		UpdateSkeletal(Dt, P, WristOut, ElbowOut);
	}
}

void ABBShooter::UpdateCamera()
{
	const FVector Rim = Hoop->GetRimCenter();
	const FVector Me = GetActorLocation();
	FVector LookAt = FMath::Lerp(Me, Rim, 0.3f);
	LookAt.Z = 160.f + Me.Z;
	Camera->SetWorldRotation((LookAt - Camera->GetComponentLocation()).Rotation());
}
