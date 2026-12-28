#include "BBFigure.h"

#include "BBBall.h"
#include "BBUtils.h"
#include "Components/StaticMeshComponent.h"

namespace
{
	// Body parts (index into Parts)
	enum EPart : int32
	{
		P_Torso, P_Head, P_Neck, P_Hips,
		P_ShoulderL, P_ShoulderR, P_UpperArmL, P_UpperArmR, P_ElbowL, P_ElbowR, P_ForeArmL, P_ForeArmR, P_HandL, P_HandR,
		P_ThighL, P_ThighR, P_KneeL, P_KneeR, P_ShinL, P_ShinR, P_FootL, P_FootR, P_EyeL, P_EyeR,
		P_PartCount
	};

	constexpr float UpperArmLen = 30.f, ForeArmLen = 28.f;
	constexpr float ThighLen = 47.f, ShinLen = 46.f;
	constexpr float HandLen = 17.f;

	// Ball center for a hand: resting on the palm.
	FVector BallOnHand(const FVector& Wrist, const FVector& Dir, const FVector& Palm)
	{
		return Wrist + Dir * BBFig::PalmCenter + Palm * (BBBallDims::Radius + BBFig::HandThick);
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

namespace BBFig
{
	void HandFrame(float AngleDeg, const FVector& PalmSide, float Roll, FVector& OutDir, FVector& OutPalm)
	{
		const float A = FMath::DegreesToRadians(AngleDeg);
		OutDir = FVector(FMath::Cos(A), 0.f, FMath::Sin(A));
		const FVector InPlane(FMath::Sin(A), 0.f, -FMath::Cos(A)); // palm up when the fingers point back
		OutPalm = FMath::Lerp(PalmSide, InPlane, Roll).GetSafeNormal();
	}

	FVector Lean(const FVector& RelToPelvis, float Deg)
	{
		float S, C;
		FMath::SinCos(&S, &C, FMath::DegreesToRadians(Deg));
		return FVector(RelToPelvis.X * C + RelToPelvis.Z * S, RelToPelvis.Y, -RelToPelvis.X * S + RelToPelvis.Z * C);
	}

	FVector HeldBall(const FBBPose& P)
	{
		FVector Dir, Palm;
		HandFrame(P.RAngle, FVector(0.f, -1.f, 0.f), P.RRoll, Dir, Palm);
		return BallOnHand(P.RWrist, Dir, Palm);
	}

	FVector ToLocal(const FBBPose& P, const FVector& TorsoRel)
	{
		return FVector(0.f, P.Sway, PelvisHeight + P.Pelvis) + Lean(TorsoRel, P.Lean);
	}

	void Gait(float Dt, const FVector& LocalVel, float MaxSpeed, float& Phase, FVector (&OutFeet)[2])
	{
		const float Speed = LocalVel.Size2D();
		const float K = FMath::Clamp(Speed / FMath::Max(MaxSpeed, 1.f), 0.f, 1.f);
		const float Stride = 45.f + 45.f * K;
		Phase += Dt * PI * Speed / Stride;
		const FVector Dir = LocalVel.GetSafeNormal2D();
		for (int32 i = 0; i < 2; ++i)
		{
			const float Ph = Phase + i * PI;
			OutFeet[i] = Dir * (0.5f * Stride * FMath::Sin(Ph) * K);
			OutFeet[i].Z = 9.f * FMath::Min(K * 3.f, 1.f) * FMath::Max(0.f, FMath::Cos(Ph));
		}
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

void UBBFigureComponent::Build(USceneComponent* Parent, const FBBFigureColors& Colors)
{
	Parts.SetNum(P_PartCount);
	auto Make = [this, Parent](EPart P, UStaticMesh* Mesh, const FLinearColor& Color)
	{
		Parts[P] = BB::AddMesh(GetOwner(), Parent, Mesh, FVector::ZeroVector, FRotator::ZeroRotator, FVector(10.f), Color, false);
	};
	Make(P_Torso, BB::Cylinder(), Colors.Jersey);
	Make(P_Head, BB::Sphere(), Colors.Skin);
	Make(P_Neck, BB::Cylinder(), Colors.Skin);
	Make(P_Hips, BB::Cylinder(), Colors.Shorts);
	// Sphere joints hide the seams between cylinders -> the figure reads as one smooth body
	Make(P_ShoulderL, BB::Sphere(), Colors.Jersey);
	Make(P_ShoulderR, BB::Sphere(), Colors.Jersey);
	Make(P_UpperArmL, BB::Cylinder(), Colors.Skin);
	Make(P_UpperArmR, BB::Cylinder(), Colors.Skin);
	Make(P_ElbowL, BB::Sphere(), Colors.Skin);
	Make(P_ElbowR, BB::Sphere(), Colors.Skin);
	Make(P_ForeArmL, BB::Cylinder(), Colors.Skin);
	Make(P_ForeArmR, BB::Cylinder(), Colors.Skin);
	Make(P_HandL, BB::Sphere(), Colors.Skin);   // stretched into a flat ellipsoid palm
	Make(P_HandR, BB::Sphere(), Colors.Skin);
	Make(P_ThighL, BB::Cylinder(), Colors.Shorts);
	Make(P_ThighR, BB::Cylinder(), Colors.Shorts);
	Make(P_KneeL, BB::Sphere(), Colors.Skin);
	Make(P_KneeR, BB::Sphere(), Colors.Skin);
	Make(P_ShinL, BB::Cylinder(), Colors.Skin);
	Make(P_ShinR, BB::Cylinder(), Colors.Skin);
	Make(P_FootL, BB::Cube(), Colors.Shoes);
	Make(P_FootR, BB::Cube(), Colors.Shoes);
	Make(P_EyeL, BB::Sphere(), Colors.Eyes);
	Make(P_EyeR, BB::Sphere(), Colors.Eyes);
}

void UBBFigureComponent::SetFigureVisible(bool bVisible)
{
	for (UStaticMeshComponent* Part : Parts)
	{
		Part->SetVisibility(bVisible);
	}
}

void UBBFigureComponent::Apply(const FTransform& X, const FBBPose& P, const FVector (&FootOffset)[2], FVector (&OutWrist)[2], FVector (&OutElbow)[2])
{
	using namespace BBFig;
	check(Parts.Num() == P_PartCount);

	// --- Hands and ball in the torso frame ---
	FVector RDir, RPalm, LDir, LPalm;
	HandFrame(P.RAngle, FVector(0.f, -1.f, 0.f), P.RRoll, RDir, RPalm);
	HandFrame(P.LAngle, FVector(0.f, 1.f, 0.f), P.LRoll, LDir, LPalm);
	const FVector BallT = BallOnHand(P.RWrist, RDir, RPalm);
	const FVector LOnBall = BallT - LPalm * (BBBallDims::Radius + HandThick) - LDir * PalmCenter;
	const FVector LWristT = FMath::Lerp(P.LWrist, LOnBall, FMath::Clamp(P.LOnBall, 0.f, 1.f));

	// --- Skeleton points (figure space) ---
	const FVector Pelvis(0.f, 0.f, PelvisHeight + P.Pelvis);
	auto Up = [&P](const FVector& TorsoRel) { return ToLocal(P, TorsoRel); };
	const FVector Neck = Up(FVector(3.f, 0.f, 52.f));
	const FVector HeadC = Up(FVector(5.f, 0.f, 69.f));

	auto W = [&X](const FVector& L) { return X.TransformPosition(L); };
	auto WD = [&X](const FVector& L) { return X.TransformVectorNoScale(L); };
	const FVector Fwd = X.GetUnitAxis(EAxis::X);
	const FVector WorldUp = X.GetUnitAxis(EAxis::Z);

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
		OutWrist[Side] = WristTarget;
		OutElbow[Side] = Elbow + (Elbow - (Shoulder + WristTarget) * 0.5f) * 2.f; // pole target pushed out past the elbow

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
	BB::PlaceSphere(Parts[P_EyeL], W(Up(FVector(14.5f, -4.f, 71.f))), 2.2f);
	BB::PlaceSphere(Parts[P_EyeR], W(Up(FVector(14.5f, 4.f, 71.f))), 2.2f);
}
