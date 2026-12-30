#include "BBZombie.h"

#include "BBCharacterAnimComponent.h"
#include "BBMoveSet.h"
#include "BBZombieLook.h"
#include "Components/SkeletalMeshComponent.h"

namespace
{
	constexpr float FallTime = 0.4f, LieTime = 1.2f, RiseTime = 0.7f;
	constexpr float SwingRecover = 0.45f;  // after the hit
	constexpr float FakeImmunityTime = 1.5f;

	const FLinearColor RottenSkin(0.22f, 0.36f, 0.16f);
	const FLinearColor RedEyes(1.f, 0.05f, 0.02f);
}

ABBZombie::ABBZombie()
{
	PrimaryActorTick.bCanEverTick = false; // driven by the player, see the class comment

	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);
	Tilt = CreateDefaultSubobject<USceneComponent>(TEXT("Tilt"));
	Tilt->SetupAttachment(Root);

	// UE5 mannequin faces +Y: rotate so it faces the actor's +X
	Body = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("Body"));
	Body->SetupAttachment(Tilt);
	Body->SetRelativeRotation(FRotator(0.f, -90.f, 0.f));
	Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Body->SetVisibility(false);

	CharacterAnim = CreateDefaultSubobject<UBBCharacterAnimComponent>(TEXT("CharacterAnim"));
	Figure = CreateDefaultSubobject<UBBFigureComponent>(TEXT("Figure"));
}

void ABBZombie::BeginPlay()
{
	Super::BeginPlay();

	FBBFigureColors Colors;
	Colors.Jersey = FLinearColor(0.35f, 0.05f, 0.05f);
	Colors.Shorts = FLinearColor(0.12f, 0.1f, 0.1f);
	Colors.Skin = RottenSkin;
	Colors.Shoes = FLinearColor(0.05f, 0.04f, 0.03f);
	Colors.Eyes = RedEyes;
	Figure->Build(Root, Colors);

	if (CharacterAnim->Setup(Body, UBBMoveSet::Resolve(TSoftObjectPtr<UBBMoveSet>())))
	{
		Figure->SetFigureVisible(false);
		BBZombieLook::Dress(Body, RottenSkin, RedEyes);
	}
}

void ABBZombie::StartPossession(const FVector& Location, const FVector& LookAt)
{
	SetActorLocationAndRotation(Location, FRotator(0.f, (LookAt - Location).Rotation().Yaw, 0.f));
	SeenPlayer = LookAt;
	Velocity = FVector::ZeroVector;
	FakeImmunity = 0.f;
	SwingCooldown = SwingPause.X;
	Enter(EState::Guard);
}

void ABBZombie::Enter(EState NewState, float Duration)
{
	State = NewState;
	StateTime = 0.f;
	StateLength = Duration;
	bSwingDone = false;
}

EBBBeat ABBZombie::OnDribbleMove(const FVector& CutDir, float BeatSpeed, float FreezeTime)
{
	const bool bInPlay = State == EState::Guard || State == EState::Swing;
	if (!bInPlay || FVector::Dist2D(GetActorLocation(), SeenPlayer) > FakeRange)
	{
		return EBBBeat::None;
	}
	if (FVector::DotProduct(Velocity, CutDir) < -BeatSpeed)
	{
		Enter(EState::Fallen, FallTime + LieTime + RiseTime);
		return EBBBeat::Fallen;
	}
	if (FakeImmunity > 0.f)
	{
		return EBBBeat::None;
	}
	FakeImmunity = FakeImmunityTime;
	Enter(EState::Frozen, FreezeTime);
	return EBBBeat::Frozen;
}

bool ABBZombie::CanBeBitten(const FVector& From) const
{
	return State != EState::Fallen && State != EState::Bitten && FVector::Dist2D(GetActorLocation(), From) < BiteRange;
}

void ABBZombie::Bite(float StunTime)
{
	Enter(EState::Bitten, StunTime);
}

float ABBZombie::GetContest(const FVector& PlayerLoc, const FVector& Rim) const
{
	if (State == EState::Fallen || State == EState::Bitten)
	{
		return 0.f;
	}
	const FVector ToMe = GetActorLocation() - PlayerLoc;
	const FVector ToRim = Rim - PlayerLoc;
	if (FVector::DotProduct(ToMe.GetSafeNormal2D(), ToRim.GetSafeNormal2D()) < 0.2f)
	{
		return 0.f; // beaten: beside or behind the shooter
	}
	const float Near = 1.f - FMath::SmoothStep(float(ContestRange.X), float(ContestRange.Y), float(ToMe.Size2D()));
	return State == EState::Frozen ? 0.5f * Near : Near;
}

float ABBZombie::GetBodyRadius() const
{
	return State == EState::Fallen ? 0.f : (State == EState::Bitten ? 45.f : 60.f);
}

bool ABBZombie::IsWindingUp() const
{
	return State == EState::Swing && !bSwingDone;
}

FVector ABBZombie::GetCarryPoint() const
{
	return GetActorTransform().TransformPosition(FVector(48.f, 0.f, 125.f));
}

bool ABBZombie::Advance(float Dt, const FBBAttackView& View)
{
	Clock += Dt;
	StateTime += Dt;
	FakeImmunity = FMath::Max(FakeImmunity - Dt, 0.f);
	SeenPlayer = FMath::VInterpTo(SeenPlayer, View.PlayerLoc, Dt, Awareness);

	bool bStole = false;
	const float Dist = FVector::Dist2D(GetActorLocation(), View.PlayerLoc);
	switch (State)
	{
	case EState::Guard:
		SwingCooldown -= Dt;
		if (View.bLive && SwingCooldown <= 0.f && Dist < StealReach)
		{
			Enter(EState::Swing, SwingWindUp + SwingRecover);
		}
		break;
	case EState::Swing:
		if (!bSwingDone && StateTime >= SwingWindUp)
		{
			bSwingDone = true;
			SwingCooldown = FMath::FRandRange(SwingPause.X, SwingPause.Y);
			bStole = View.bLive && !View.bBallProtected && Dist < StealReach;
		}
		break;
	default:
		break;
	}
	if (State != EState::Guard && StateTime >= StateLength)
	{
		Enter(EState::Guard);
	}

	Move(Dt, View);
	Draw(Dt, View);
	return bStole;
}

void ABBZombie::Move(float Dt, const FBBAttackView& View)
{
	FVector Loc = GetActorLocation();
	const FVector ToRim = (View.Rim - SeenPlayer) * FVector(1.f, 1.f, 0.f);

	FVector Desired = FVector::ZeroVector;
	if (State == EState::Guard && (View.bLive || View.bShooting))
	{
		// Spot on the line player -> rim, closer to the player when there is little room left under the basket
		const float Gap = FMath::Clamp(float(ToRim.Size()) - 50.f, 60.f, GuardGap);
		const FVector Spot = SeenPlayer + ToRim.GetSafeNormal() * Gap;
		Desired = (Spot - Loc) * FVector(1.f, 1.f, 0.f) * 4.f;

		// The player is in the way (it was beaten): go around, not through
		const FVector FromPlayer = (Loc - View.PlayerLoc) * FVector(1.f, 1.f, 0.f);
		if (FromPlayer.Size() < 95.f && FVector::DotProduct(FromPlayer, Desired) < 0.f)
		{
			FVector Around = FVector::CrossProduct(FVector::UpVector, FromPlayer.GetSafeNormal());
			if (FVector::DotProduct(Around, Desired) < 0.f)
			{
				Around = -Around;
			}
			Desired = Around * MoveSpeed;
		}
		const float Shamble = 1.f + 0.12f * FMath::Sin(Clock * 7.f);
		Desired = Desired.GetClampedToMaxSize(MoveSpeed * (View.bShooting ? 0.4f : 1.f) * Shamble);
	}
	Velocity = FMath::VInterpTo(Velocity, Desired, Dt, State == EState::Guard ? 6.f : 9.f);
	Loc += Velocity * Dt;

	const FVector FromPlayer = (Loc - View.PlayerLoc) * FVector(1.f, 1.f, 0.f);
	const float Radius = GetBodyRadius();
	if (FromPlayer.Size() < Radius)
	{
		const FVector Out = FromPlayer.IsNearlyZero() ? ToRim.GetSafeNormal() : FromPlayer.GetSafeNormal();
		Loc = FVector(View.PlayerLoc.X, View.PlayerLoc.Y, Loc.Z) + Out * Radius;
	}

	FRotator Face = GetActorRotation();
	if (State == EState::Guard || State == EState::Swing)
	{
		const FRotator Want(0.f, (SeenPlayer - Loc).Rotation().Yaw, 0.f);
		Face = FMath::RInterpTo(Face, Want, Dt, 8.f);
	}
	SetActorLocationAndRotation(Loc, Face);
}

float ABBZombie::FallAmount() const
{
	if (State != EState::Fallen)
	{
		return 0.f;
	}
	const float Down = FMath::Clamp(StateTime / FallTime, 0.f, 1.f);
	const float Up = FMath::Clamp((StateTime - FallTime - LieTime) / RiseTime, 0.f, 1.f);
	return Down * Down * (1.f - FMath::SmoothStep(0.f, 1.f, Up));
}

FBBPose ABBZombie::MakePose(const FBBAttackView& View, FBBBodyStyle& OutStyle) const
{
	const float Slow = FMath::Sin(Clock * 1.7f), Fast = FMath::Sin(Clock * 3.1f + 0.8f);

	// Classic zombie: hunched, head to the side, arms reaching for the player at uneven heights
	FBBPose P;
	P.Pelvis = -10.f + 2.f * Slow;
	P.Lean = 14.f + 3.f * Slow;
	P.Sway = 4.f * Slow;
	P.Stance = 8.f;
	P.Dribble = 0.4f;
	P.LOnBall = 0.f;
	P.RWrist = FVector(42.f, 17.f, 42.f + 4.f * Fast);
	P.LWrist = FVector(38.f, -20.f, 32.f - 4.f * Slow);
	P.RAngle = -25.f;
	P.LAngle = -35.f;
	P.RRoll = P.LRoll = 1.f;
	OutStyle.SpineLean = 14.f + 3.f * Slow;
	OutStyle.SpineRoll = 5.f * Slow;
	OutStyle.HeadPitch = -8.f;
	OutStyle.HeadRoll = 18.f + 5.f * Fast;

	switch (State)
	{
	case EState::Guard:
		if (View.bShooting)
		{
			P.Pelvis = 0.f;
			P.Lean = 2.f;
			P.RWrist = FVector(22.f, 16.f, 102.f);
			P.LWrist = FVector(18.f, -20.f, 96.f);
			P.RAngle = P.LAngle = 80.f;
			OutStyle.SpineLean = 2.f;
			OutStyle.HeadPitch = -20.f;
		}
		break;
	case EState::Swing:
		if (StateTime < SwingWindUp)
		{
			P.RWrist = FVector(8.f, 34.f, 88.f); // arm up and back: the warning
			P.RAngle = 110.f;
			OutStyle.SpineLean = 4.f;
			OutStyle.SpineRoll = 12.f;
		}
		else
		{
			P.RWrist = FVector(50.f, -12.f, 2.f); // down across the ball
			P.Lean = 28.f;
			OutStyle.SpineLean = 32.f;
			OutStyle.SpineRoll = -10.f;
		}
		break;
	case EState::Frozen:
		P.Lean = -4.f;
		P.RWrist = FVector(26.f, 40.f, 40.f);
		P.LWrist = FVector(26.f, -40.f, 40.f);
		OutStyle.SpineLean = -6.f;
		OutStyle.HeadRoll = -20.f;
		break;
	case EState::Fallen:
		P.Lean = -4.f;
		P.RWrist = FVector(12.f, 50.f, 70.f + 8.f * Fast);
		P.LWrist = FVector(12.f, -50.f, 62.f - 8.f * Fast);
		OutStyle.SpineLean = 0.f;
		OutStyle.HeadPitch = 10.f;
		break;
	case EState::Bitten:
		// Slumped, arms hanging, swaying
		P.Pelvis = -20.f;
		P.Lean = 38.f + 4.f * Fast;
		P.Sway = 9.f * Slow;
		P.RWrist = FVector(24.f, 20.f, -4.f);
		P.LWrist = FVector(20.f, -22.f, -8.f);
		P.RAngle = P.LAngle = -80.f;
		OutStyle.SpineLean = 40.f + 4.f * Fast;
		OutStyle.SpineRoll = 10.f * Slow;
		OutStyle.HeadPitch = 30.f;
		OutStyle.HeadRoll = 25.f * Slow;
		break;
	}
	return P;
}

void ABBZombie::Draw(float Dt, const FBBAttackView& View)
{
	FBBBodyStyle WantStyle;
	const FBBPose Want = MakePose(View, WantStyle);
	const float Rate = State == EState::Swing && bSwingDone ? 22.f : 9.f;
	const float Alpha = 1.f - FMath::Exp(-Rate * Dt);
	Pose = FBBPose::Blend(Pose, Want, Alpha);
	Style = FBBBodyStyle::Blend(Style, WantStyle, Alpha);

	// Falls flat on its back around the heels; a small hop on a contest
	const float Fall = FallAmount();
	const bool bContesting = View.bShooting && State == EState::Guard;
	ArmsUp = FMath::FInterpTo(ArmsUp, bContesting ? 1.f : 0.f, Dt, 6.f);
	Tilt->SetRelativeLocationAndRotation(FVector(0.f, 0.f, 12.f * Fall + 14.f * ArmsUp), FRotator(86.f * Fall, 0.f, 0.f));

	const FVector LocalVel = GetActorTransform().InverseTransformVectorNoScale(Velocity);
	BBFig::Gait(Dt, LocalVel, MoveSpeed, GaitPhase, Feet);

	FVector Wrist[2], Elbow[2];
	Figure->Apply(Tilt->GetComponentTransform(), Pose, Feet, Wrist, Elbow);

	FBBAnimFrameInput In;
	In.LocalVelocity = LocalVel;
	In.MaxMoveSpeed = MoveSpeed;
	In.bBallHeld = false;
	In.bProceduralArms = true;
	In.Style = Style;
	CharacterAnim->UpdateBody(Dt, In, Wrist, Elbow);
}
