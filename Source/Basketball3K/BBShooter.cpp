#include "BBShooter.h"

#include "BBBall.h"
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
		P_Torso, P_Head, P_Hips,
		P_UpperArmL, P_UpperArmR, P_ForeArmL, P_ForeArmR, P_HandL, P_HandR,
		P_ThighL, P_ThighR, P_ShinL, P_ShinR, P_FootL, P_FootR,
		P_PartCount
	};

	// Skeleton, cm. Local space: X = towards the hoop, Y = right, Z = up, origin on the floor.
	constexpr float PelvisHeight = 95.f;
	constexpr float UpperArmLen = 30.f, ForeArmLen = 28.f;
	constexpr float ThighLen = 47.f, ShinLen = 46.f;

	// Animation timeline, seconds
	constexpr float ReleaseTime = 0.42f;
	constexpr float AnimEnd = 1.15f;

	// Ball positions relative to the pelvis
	const FVector BallHold(32.f, 0.f, 8.f);
	const FVector BallSet(16.f, 0.f, 42.f);      // in front of the face
	const FVector BallRelease(20.f, 0.f, 101.f); // arms extended overhead
	const FVector HandRest(4.f, 24.f, -12.f);    // arms down (Y mirrored for left)

	const FLinearColor Jersey(0.1f, 0.25f, 0.75f);
	const FLinearColor Shorts(0.08f, 0.15f, 0.45f);
	const FLinearColor Skin(0.62f, 0.42f, 0.3f);
	const FLinearColor Shoes(0.08f, 0.08f, 0.08f);

	float Ease(float A, float B, float Alpha) { return FMath::InterpEaseInOut(A, B, FMath::Clamp(Alpha, 0.f, 1.f), 2.f); }
	FVector Ease(const FVector& A, const FVector& B, float Alpha) { return FMath::InterpEaseInOut(A, B, FMath::Clamp(Alpha, 0.f, 1.f), 2.f); }

	// Piecewise eased curve through (time, value) keys.
	float Track(const TArray<FVector2D>& Keys, float T)
	{
		if (T <= Keys[0].X) return float(Keys[0].Y);
		for (int32 i = 1; i < Keys.Num(); ++i)
		{
			if (T <= Keys[i].X)
			{
				const float Span = FMath::Max(float(Keys[i].X - Keys[i - 1].X), KINDA_SMALL_NUMBER);
				const float Alpha = (T - float(Keys[i - 1].X)) / Span;
				return Ease(float(Keys[i - 1].Y), float(Keys[i].Y), Alpha);
			}
		}
		return float(Keys.Last().Y);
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

ABBShooter::ABBShooter()
{
	PrimaryActorTick.bCanEverTick = true;

	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);

	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
	Camera->SetupAttachment(Root);
	Camera->SetRelativeLocation(FVector(-320.f, 120.f, 220.f));
	Camera->SetFieldOfView(70.f);
	Camera->bUsePawnControlRotation = false;
}

void ABBShooter::BeginPlay()
{
	Super::BeginPlay();

	BuildBody();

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
	Make(P_Hips, BB::Cylinder(), Shorts);
	Make(P_UpperArmL, BB::Cylinder(), Skin);
	Make(P_UpperArmR, BB::Cylinder(), Skin);
	Make(P_ForeArmL, BB::Cylinder(), Skin);
	Make(P_ForeArmR, BB::Cylinder(), Skin);
	Make(P_HandL, BB::Sphere(), Skin);
	Make(P_HandR, BB::Sphere(), Skin);
	Make(P_ThighL, BB::Cylinder(), Shorts);
	Make(P_ThighR, BB::Cylinder(), Shorts);
	Make(P_ShinL, BB::Cylinder(), Skin);
	Make(P_ShinR, BB::Cylinder(), Skin);
	Make(P_FootL, BB::Cube(), Shoes);
	Make(P_FootR, BB::Cube(), Shoes);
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
	UpdateShot(DeltaSeconds);
	UpdatePose();
	UpdateCamera();
}

void ABBShooter::HandleInput()
{
	APlayerController* PC = Cast<APlayerController>(GetController());
	if (!PC)
	{
		return;
	}

	if (PC->WasInputKeyJustPressed(EKeys::R))
	{
		ResetGame();
		return;
	}

	if (State != EBBShotState::Ready)
	{
		return;
	}

	if (PC->WasInputKeyJustPressed(EKeys::SpaceBar))
	{
		StartShot();
	}
	else if (PC->WasInputKeyJustPressed(EKeys::W) || PC->WasInputKeyJustPressed(EKeys::Up))
	{
		ShotDistance = FMath::Clamp(ShotDistance - DistanceStep, MinDistance, MaxDistance);
		PlaceAtSpot();
	}
	else if (PC->WasInputKeyJustPressed(EKeys::S) || PC->WasInputKeyJustPressed(EKeys::Down))
	{
		ShotDistance = FMath::Clamp(ShotDistance + DistanceStep, MinDistance, MaxDistance);
		PlaceAtSpot();
	}
}

void ABBShooter::StartShot()
{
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
	const FVector Backspin = FVector::CrossProduct(DirH, FVector::UpVector) * 360.f;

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
		if (State == EBBShotState::Shooting && AnimTime >= ReleaseTime)
		{
			ReleaseBall();
		}
		if (AnimTime > AnimEnd)
		{
			AnimTime = -1.f;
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
}

void ABBShooter::UpdatePose()
{
	// --- 1. Animation curves (local space) ---
	float PelvisOffset;
	FVector BallRel = BallHold;           // relative to pelvis
	FVector HandTargetRel = BallRelease;  // used when the ball is not in the hands
	bool bHandsOnBall = bBallHeld;

	if (AnimTime >= 0.f)
	{
		const float T = AnimTime;
		static const TArray<FVector2D> PelvisKeys = {
			{ 0.f, 0.f }, { 0.24f, -14.f }, { 0.42f, 20.f }, { 0.52f, 24.f }, { 0.72f, 0.f }, { 0.84f, -8.f }, { AnimEnd, 0.f } };
		PelvisOffset = Track(PelvisKeys, T);

		if (T < 0.24f)
		{
			BallRel = Ease(BallHold, BallSet, T / 0.24f);
		}
		else
		{
			BallRel = Ease(BallSet, BallRelease, (T - 0.24f) / (ReleaseTime - 0.24f));
		}

		// Follow-through: hold the "gooseneck", then lower the arms
		const FVector FollowThrough = BallRelease + FVector(8.f, 0.f, -4.f);
		HandTargetRel = T < 0.8f ? FollowThrough : Ease(FollowThrough, HandRest, (T - 0.8f) / (AnimEnd - 0.8f));
	}
	else
	{
		PelvisOffset = -2.f + 1.5f * FMath::Sin(IdleClock * 2.5f);
		BallRel = BallHold + FVector(0.f, 0.f, FMath::Sin(IdleClock * 2.5f + 0.6f) * 1.5f);
		HandTargetRel = HandRest;
	}

	// --- 2. Skeleton points (local) ---
	const FVector Pelvis(0.f, 0.f, PelvisHeight + PelvisOffset);
	const FVector Neck = Pelvis + FVector(3.f, 0.f, 52.f);
	const FVector HeadC = Neck + FVector(1.f, 0.f, 17.f);
	const float FootLift = FMath::Max(0.f, PelvisOffset - 3.f);
	const FVector BallLocal = Pelvis + BallRel;

	if (bBallHeld && Ball)
	{
		Ball->Hold(GetActorTransform().TransformPosition(BallLocal));
	}

	const FTransform& X = GetActorTransform();
	auto W = [&X](const FVector& L) { return X.TransformPosition(L); };
	const FVector Fwd = X.GetUnitAxis(EAxis::X);
	const FVector Up = X.GetUnitAxis(EAxis::Z);

	for (int32 Side = 0; Side < 2; ++Side)
	{
		const float S = Side == 0 ? -1.f : 1.f; // left = -Y

		// Arm
		const FVector Shoulder = Pelvis + FVector(3.f, 20.f * S, 48.f);
		FVector HandTarget;
		if (bHandsOnBall)
		{
			HandTarget = BallLocal + FVector(-4.f, 11.f * S, -2.f);
		}
		else if (AnimTime >= 0.f)
		{
			HandTarget = Pelvis + HandTargetRel + FVector(0.f, 7.f * S, 0.f);
		}
		else
		{
			HandTarget = Pelvis + FVector(HandRest.X, HandRest.Y * S, HandRest.Z);
		}
		FVector Hand;
		const FVector Elbow = SolveTwoBone(Shoulder, HandTarget, FVector(-0.2f, 0.6f * S, -1.f), UpperArmLen, ForeArmLen, Hand);

		BB::PlaceSegment(Parts[Side == 0 ? P_UpperArmL : P_UpperArmR], W(Shoulder), W(Elbow), 5.5f, 5.5f, Fwd);
		BB::PlaceSegment(Parts[Side == 0 ? P_ForeArmL : P_ForeArmR], W(Elbow), W(Hand), 4.5f, 4.5f, Fwd);
		BB::PlaceSphere(Parts[Side == 0 ? P_HandL : P_HandR], W(Hand), 5.f);

		// Leg (knees bend forward)
		const FVector Hip = Pelvis + FVector(0.f, 11.f * S, -4.f);
		const FVector Ankle(0.f, 14.f * S, 9.f + FootLift);
		FVector AnkleReached;
		const FVector Knee = SolveTwoBone(Hip, Ankle, FVector(1.f, 0.f, 0.f), ThighLen, ShinLen, AnkleReached);

		BB::PlaceSegment(Parts[Side == 0 ? P_ThighL : P_ThighR], W(Hip), W(Knee), 8.f, 8.f, Fwd);
		BB::PlaceSegment(Parts[Side == 0 ? P_ShinL : P_ShinR], W(Knee), W(AnkleReached), 5.5f, 5.5f, Fwd);
		BB::PlaceSegment(Parts[Side == 0 ? P_FootL : P_FootR],
			W(AnkleReached + FVector(-6.f, 0.f, -5.f)), W(AnkleReached + FVector(18.f, 0.f, -5.f)), 4.f, 5.5f, Up);
	}

	BB::PlaceSegment(Parts[P_Hips], W(Pelvis + FVector(0.f, -16.f, -2.f)), W(Pelvis + FVector(0.f, 16.f, -2.f)), 11.f, 11.f, Fwd);
	BB::PlaceSegment(Parts[P_Torso], W(Pelvis), W(Neck), 12.f, 19.f, Fwd);
	BB::PlaceSphere(Parts[P_Head], W(HeadC), 11.f);
}

void ABBShooter::UpdateCamera()
{
	const FVector Rim = Hoop->GetRimCenter();
	const FVector Me = GetActorLocation();
	FVector LookAt = FMath::Lerp(Me, Rim, 0.45f);
	LookAt.Z = 200.f + Me.Z;
	Camera->SetWorldRotation((LookAt - Camera->GetComponentLocation()).Rotation());
}
