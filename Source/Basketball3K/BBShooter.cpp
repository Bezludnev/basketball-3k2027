#include "BBShooter.h"

#include "BBBall.h"
#include "BBCharacterAnimComponent.h"
#include "BBMoveSet.h"
#include "Components/SkeletalMeshComponent.h"
#include "BBGym.h"
#include "BBHoop.h"
#include "BBZombie.h"
#include "BBZombieLook.h"
#include "Camera/CameraComponent.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"

using namespace BBFig;

namespace
{
	const FBBHandleSpec& HandleSpec(EBBHandle H)
	{
		static const FBBHandleSpec Specs[] = {
			{ 0.34f, 220.f, 60.f, 0.35f, false },  // crossover
			{ 0.42f, 160.f, 50.f, 0.5f, true },    // between the legs
			{ 0.52f, 320.f, 30.f, 0.3f, true } };  // behind the back
		return Specs[int32(H)];
	}

	// Bite lunge: forward, teeth at BiteHit, back up
	constexpr float BiteLength = 0.55f, BiteHit = 0.2f;
	float BiteCurve(float T)
	{
		return T < 0.f ? 0.f : FMath::SmoothStep(0.f, BiteHit, T) * (1.f - FMath::SmoothStep(BiteHit + 0.05f, BiteLength, T));
	}


	const FLinearColor PlayerSkin(0.3f, 0.5f, 0.3f);
	const FLinearColor PlayerEyes(1.f, 0.8f, 0.1f);

	constexpr float ThreePointRadius = 675.f, ThreePointSide = 660.f;

	// Shot timeline, seconds (one-motion jump shot, right-handed):
	// 0.00 hold -> 0.16 dip -> 0.38 set point above the forehead -> 0.45 take-off
	// -> 0.56 release just before the apex (0.60) -> wrist flick / gooseneck -> 0.76 landing -> 1.50 rest
	constexpr float ReleaseTime = 0.56f;
	constexpr float AnimEnd = 1.5f;

	const FVector HandRest(4.f, 24.f, -12.f);    // wrist with arms down (Y mirrored for left)
	const FVector HoldWrist(24.f, 14.5f, 6.f);   // right wrist holding the ball at the waist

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
	Camera->bUsePawnControlRotation = false;

	// UE5 mannequin faces +Y: rotate so it faces the actor's +X (towards the hoop)
	Body = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("Body"));
	Body->SetupAttachment(Root);
	Body->SetRelativeRotation(FRotator(0.f, -90.f, 0.f));
	Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Body->SetVisibility(false);

	CharacterAnim = CreateDefaultSubobject<UBBCharacterAnimComponent>(TEXT("CharacterAnim"));
	Figure = CreateDefaultSubobject<UBBFigureComponent>(TEXT("Figure"));
}

void ABBShooter::BeginPlay()
{
	Super::BeginPlay();

	FBBFigureColors Colors;
	Colors.Jersey = FLinearColor(0.1f, 0.25f, 0.75f);
	Colors.Shorts = FLinearColor(0.08f, 0.15f, 0.45f);
	Colors.Skin = PlayerSkin;
	Colors.Shoes = FLinearColor(0.08f, 0.08f, 0.08f);
	Colors.Eyes = PlayerEyes;
	Figure->Build(Root, Colors);
	SetupSkeletal();

	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Ball = GetWorld()->SpawnActor<ABBBall>(GetActorLocation() + FVector(0, 0, 120.f), FRotator::ZeroRotator, Params);
	Zombie = GetWorld()->SpawnActor<ABBZombie>(FVector::ZeroVector, FRotator::ZeroRotator, Params);

	bInGym = BBGym::IsAvailable();
	ResolveWorldRefs();
	ResetGame();
}

void ABBShooter::SetupSkeletal()
{
	if (!bUseSkeletalCharacter || !CharacterAnim->Setup(Body, UBBMoveSet::Resolve(MoveSetAsset)))
	{
		return;
	}
	Figure->SetFigureVisible(false);
	if (!BBZombieLook::IsSculpted(Body)) // the sculpted player stays as he is in the scene
	{
		BBZombieLook::Dress(Body, PlayerSkin, PlayerEyes);
	}
}

FBBAnimFrameInput ABBShooter::MakeAnimInput(float JumpLift) const
{
	FBBAnimFrameInput In;
	In.LocalVelocity = GetActorTransform().InverseTransformVectorNoScale(MoveVelocity);
	In.MaxMoveSpeed = MoveSpeed;
	In.bBallHeld = bBallHeld;
	In.bShooting = AnimTime >= 0.f;
	In.bDribbling = bBallHeld && State == EBBShotState::Ready && AnimTime < 0.f;
	In.JumpLift = JumpLift;
	In.DribbleSide = DribbleSide;
	In.bProceduralArms = In.bProceduralBall = In.bDribbling && bCrossover;
	In.BallLocal = LastBallLocal;

	// Zombie posture: slouched, head hanging to one side. Straightens up for the shot, dives forward for a bite.
	const float Loose = Slouch * (In.bShooting ? 0.25f : 1.f);
	const float BiteK = BiteCurve(BiteTime);
	In.Style.SpineLean = 7.f * Loose + 30.f * BiteK;
	In.Style.SpineRoll = 4.f * Loose * FMath::Sin(IdleClock * 1.9f);
	In.Style.HeadPitch = -4.f * Loose - 15.f * BiteK;
	In.Style.HeadRoll = (15.f + 4.f * FMath::Sin(IdleClock * 2.7f)) * Loose * (1.f - BiteK);
	return In;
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
	return Hoop && Ball && Zombie;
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
	UpdateDefence(DeltaSeconds);
	UpdateDribble(DeltaSeconds);
	UpdateShot(DeltaSeconds);
	UpdatePose(DeltaSeconds);
	// After UpdatePose (which feeds the body): advances the mocap dribble and places the held ball
	CharacterAnim->UpdateBall(DeltaSeconds, Ball, MakeAnimInput(0.f), float(GetActorLocation().Z));
	if (bStolen)
	{
		Ball->Hold(FMath::VInterpTo(Ball->GetActorLocation(), Zombie->GetCarryPoint(), DeltaSeconds, 14.f));
	}
	UpdateCamera();
}

void ABBShooter::UpdateDefence(float Dt)
{
	if (State == EBBShotState::Ready)
	{
		ShotClock = FMath::Max(ShotClock - Dt, 0.f);
	}
	BurstLeft = FMath::Max(BurstLeft - Dt, 0.f);
	if (BiteTime >= 0.f)
	{
		const bool bBefore = BiteTime < BiteHit;
		BiteTime += Dt;
		if (bBefore && BiteTime >= BiteHit)
		{
			Zombie->Bite(BiteStunTime);
			ShowMessage(TEXT("CHOMP!"), true);
		}
		if (BiteTime >= BiteLength)
		{
			BiteTime = -1.f;
		}
	}

	FBBAttackView View;
	View.PlayerLoc = GetActorLocation();
	View.Rim = Hoop->GetRimCenter();
	View.bLive = State == EBBShotState::Ready;
	View.bShooting = State == EBBShotState::Shooting;
	View.bBallProtected = BiteTime >= 0.f || (bCrossover && HandleSpec(Handle).bProtected);
	if (Zombie->Advance(Dt, View))
	{
		bBallHeld = false;
		bStolen = true;
		FinishPossession(0, TEXT("STOLEN!"));
	}
	else if (State == EBBShotState::Ready && ShotClock <= 0.f)
	{
		bBallHeld = false;
		Ball->Launch(FVector::ZeroVector, FVector::ZeroVector); // drops it
		FinishPossession(0, TEXT("SHOT CLOCK!"));
	}
}

float ABBShooter::BallSide() const
{
	return CharacterAnim->HasMocap() && !bCrossover ? CharacterAnim->GetBallSide() : DribbleSide;
}

float ABBShooter::GetContest() const
{
	if (State != EBBShotState::Ready)
	{
		return LockedContest;
	}
	return Zombie && Hoop ? Zombie->GetContest(GetActorLocation(), Hoop->GetRimCenter()) : 0.f;
}

bool ABBShooter::CanBite() const
{
	return State == EBBShotState::Ready && BitesLeft > 0 && BiteTime < 0.f && !bCrossover
		&& Zombie && Zombie->CanBeBitten(GetActorLocation());
}

void ABBShooter::TryBite()
{
	if (!CanBite())
	{
		// A miss-click never costs a bite
		if (BiteTime < 0.f && !bCrossover)
		{
			ShowMessage(BitesLeft > 0 ? TEXT("TOO FAR TO BITE") : TEXT("NO BITES LEFT"), false);
		}
		return;
	}
	--BitesLeft;
	BiteTime = 0.f;
	MoveVelocity += (Zombie->GetActorLocation() - GetActorLocation()).GetSafeNormal2D() * 250.f;
}

void ABBShooter::ShowMessage(const TCHAR* Text, bool bGood)
{
	Message = Text;
	bMessageGood = bGood;
	MessageWorldTime = GetWorld()->GetTimeSeconds();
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

	// --- Dribble moves: right stick flick (re-armed when the stick returns) or buttons ---
	const FVector2D Flick(PC->GetInputAnalogKeyState(EKeys::Gamepad_RightX), PC->GetInputAnalogKeyState(EKeys::Gamepad_RightY));
	bool bHandleInput = false;
	EBBHandle Wanted = EBBHandle::Crossover;
	if (Flick.Size() < 0.3f)
	{
		bRightStickArmed = true;
	}
	else if (bRightStickArmed && Flick.Size() > FlickThreshold)
	{
		bRightStickArmed = false;
		bGamepadActive = true;
		if (FMath::Abs(Flick.X) >= FMath::Abs(Flick.Y))
		{
			bHandleInput = FMath::Sign(float(Flick.X)) != FMath::Sign(BallSide()); // flick towards the other hand
		}
		else
		{
			bHandleInput = true;
			Wanted = Flick.Y > 0.f ? EBBHandle::BetweenLegs : EBBHandle::BehindBack;
		}
	}
	if (Pressed({ EKeys::Q, EKeys::Gamepad_LeftShoulder, EKeys::Gamepad_RightShoulder }))
	{
		bHandleInput = true;
		Wanted = EBBHandle::Crossover;
	}
	else if (Pressed({ EKeys::E }))
	{
		bHandleInput = true;
		Wanted = EBBHandle::BetweenLegs;
	}
	else if (Pressed({ EKeys::C }))
	{
		bHandleInput = true;
		Wanted = EBBHandle::BehindBack;
	}

	if (State != EBBShotState::Ready)
	{
		return;
	}

	if (bHandleInput && !bCrossover)
	{
		bCrossRequested = true;
		RequestedHandle = Wanted;
	}

	if (Pressed({ EKeys::F, EKeys::Gamepad_FaceButton_Right }))
	{
		TryBite();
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
	const FVector Desired = bCanMove ? (Fwd * Stick.X + Right * Stick.Y) * MoveSpeed * (BurstLeft > 0.f ? BurstScale : 1.f) : FVector::ZeroVector;
	MoveVelocity = FMath::VInterpTo(MoveVelocity, Desired, Dt, bCanMove ? 12.f : 14.f);

	const FVector Rim = Hoop->GetRimCenter();
	const FVector Origin = Hoop->GetActorLocation();
	FVector Pos = GetActorLocation() + MoveVelocity * Dt;
	if (AnimTime >= 0.f)
	{
		// Shot clips with travel (layup run-in) move the player
		const FVector RootMotion = CharacterAnim->TakeShotRootMotion(AnimTime) * LayupTravelScale;
		Pos += GetActorTransform().TransformVectorNoScale(RootMotion);
	}

	// The zombie is solid while it stands: slide around it
	const float ZombieRadius = Zombie->GetBodyRadius();
	const FVector FromZombie = (Pos - Zombie->GetActorLocation()) * FVector(1.f, 1.f, 0.f);
	if (FromZombie.Size() < ZombieRadius && !FromZombie.IsNearlyZero())
	{
		Pos += FromZombie.GetSafeNormal() * (ZombieRadius - FromZombie.Size());
	}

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

	Gait(Dt, GetActorTransform().InverseTransformVectorNoScale(MoveVelocity), MoveSpeed, GaitPhase, FootOffset);
}

void ABBShooter::UpdateDribble(float Dt)
{
	if (!(State == EBBShotState::Ready && bBallHeld))
	{
		return;
	}
	if (bCrossRequested && !bCrossover && CharacterAnim->HasMocap())
	{
		// The mocap dribble has its own rhythm: start right away from the hand that has the ball
		DribbleSide = CharacterAnim->GetBallSide();
		DribbleU = 0.f;
		StartHandle();
	}
	if (bCrossover)
	{
		CrossU += Dt / HandleSpec(Handle).Time;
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
			StartHandle();
		}
	}
}

void ABBShooter::StartHandle()
{
	bCrossRequested = false;
	bCrossover = true;
	Handle = RequestedHandle;
	CrossU = DribbleU;
	DribbleU = 0.f;

	// Sideways burst towards the new ball hand, and whatever the zombie makes of it
	const FBBHandleSpec& Spec = HandleSpec(Handle);
	const FVector Right = FVector::CrossProduct(FVector::UpVector, GetActorForwardVector().GetSafeNormal2D());
	const FVector CutDir = Right * -DribbleSide;
	MoveVelocity += CutDir * Spec.Cut;
	BurstLeft = Spec.Time + BurstTime;
	if (Zombie->OnDribbleMove(CutDir, Spec.BeatSpeed, Spec.FreezeTime) == EBBBeat::Fallen)
	{
		ShowMessage(TEXT("ANKLE BREAKER!"), true);
	}
}

void ABBShooter::StartShot()
{
	LockedContest = GetContest();
	bCrossover = bCrossRequested = false;
	const FVector FromHoop = Hoop->GetActorTransform().InverseTransformPosition(GetActorLocation());
	ShotPoints = CurrentDistance > ThreePointRadius || FMath::Abs(FromHoop.Y) > ThreePointSide ? 3 : 2;

	// On the move close to the rim the shot becomes a layup (needs the layup clip)
	bLayupShot = false;
	LayupTravelScale = 1.f;
	EBBShotKind Kind = EBBShotKind::JumpShot;
	if (const UBBMoveSet* MS = CharacterAnim->HasLayup() ? CharacterAnim->GetMoveSet() : nullptr)
	{
		const FVector LocalVel = GetActorTransform().InverseTransformVectorNoScale(MoveVelocity);
		const bool bStickHeld = MoveInput.SizeSquared() > 0.09f;
		const bool bFastEnough = LocalVel.Size2D() > MS->LayupMinSpeed;
		const bool bNotAway = LocalVel.GetSafeNormal2D().X > -0.3f; // driving in or across, not backing off
		if (bStickHeld && bFastEnough && bNotAway && CurrentDistance < MS->LayupMaxDistance)
		{
			Kind = EBBShotKind::Layup;
		}
	}

	// Mocap replaces the procedural shot timeline with the clip's own release / end
	FBBShotTiming Timing;
	if (CharacterAnim->PlayShot(Kind, Timing))
	{
		ShotReleaseAt = Timing.ReleaseAt;
		ShotEndAt = Timing.EndAt;
		bLayupShot = Timing.Kind == EBBShotKind::Layup;
		if (bLayupShot)
		{
			// Scale the clip's run-in so the release happens at the right distance from the rim
			const float Ideal = CurrentDistance - CharacterAnim->GetMoveSet()->LayupReleaseDistance;
			const float Fwd = float(Timing.Travel.X);
			LayupTravelScale = Fwd > 30.f ? FMath::Clamp(Ideal / Fwd, 0.25f, 1.3f) : 1.f;
			UE_LOG(LogTemp, Log, TEXT("[Basketball3K] Layup from %.0f cm, clip run-in %.0f cm, scale %.2f"), CurrentDistance, Fwd, LayupTravelScale);
		}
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
	const float AngleDeg = bLayupShot && CharacterAnim->GetMoveSet() ? CharacterAnim->GetMoveSet()->LayupLaunchAngle : LaunchAngleDeg;
	float Theta = FMath::DegreesToRadians(AngleDeg);
	float Denom = 2.f * FMath::Square(FMath::Cos(Theta)) * (D * FMath::Tan(Theta) - H);
	while (Denom <= 1.f && Theta < FMath::DegreesToRadians(80.f))
	{
		Theta += FMath::DegreesToRadians(2.f);
		Denom = 2.f * FMath::Square(FMath::Cos(Theta)) * (D * FMath::Tan(Theta) - H);
	}
	const float Speed = FMath::Sqrt(G * D * D / FMath::Max(Denom, 1.f));

	// Timing error -> speed error (too early = short, too late = long), plus a little hand shake
	const float SpeedFactor = 1.f + (LockedMeter - SweetSpot) * SpeedErrorScale * GetContestPenalty();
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
			CharacterAnim->StopShot();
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
			const bool bTouched = Ball->HasTouchedHoop();
			FinishPossession(bMadeThisShot ? ShotPoints : 0,
				bMadeThisShot ? (bTouched ? TEXT("SCORE!") : TEXT("SWISH!")) : (bTouched ? TEXT("MISS") : TEXT("AIRBALL")));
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
				StartPossession();
			}
		}
	}
}

void ABBShooter::FinishPossession(int32 Points, const TCHAR* Text)
{
	const bool bScored = Points > 0;
	++Attempts;
	Made += bScored ? 1 : 0;
	Score += Points;
	History.Add(bScored);
	ShowMessage(Text, bScored);

	State = EBBShotState::Result;
	ResultTimer = 1.4f;
	bCrossover = bCrossRequested = false;
}

void ABBShooter::StartPossession()
{
	State = EBBShotState::Ready;
	bBallHeld = true;
	bStolen = false;
	if (AnimTime >= 0.f)
	{
		AnimTime = -1.f;
		CharacterAnim->StopShot();
	}
	MeterClock = 0.f;
	DribbleU = 0.f;
	DribbleSide = 1.f;
	bCrossover = bCrossRequested = false;
	BurstLeft = 0.f;
	BiteTime = -1.f;
	LockedContest = 0.f;
	ShotClock = ShotClockTime;
	BitesLeft = BitesPerPossession;

	PlaceAtSpot();
	if (Hoop && Zombie)
	{
		const FVector Me = GetActorLocation();
		Zombie->StartPossession(Me + GetActorForwardVector().GetSafeNormal2D() * 250.f, Me);
	}
}

void ABBShooter::ResetGame()
{
	Attempts = 0;
	Made = 0;
	Score = 0;
	History.Reset();
	Message.Reset();
	MessageWorldTime = -100.f;
	StartPossession();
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
		const float Across = D.bInHand ? 1.f : D.Flight;
		const float Arc = FMath::Sin(PI * Across);
		switch (Handle)
		{
		case EBBHandle::Crossover:
			// Constant sideways speed during the flight -> V-shaped bounce in front of the body, caught by the other hand
			BallL.X = SpotX + 10.f * Arc;
			BallL.Y = S * SpotY * (1.f - 2.f * Across);
			break;
		case EBBHandle::BetweenLegs:
			// Straight through under the pelvis; the feet are staggered in UpdatePose
			BallL.X = SpotX * (1.f - Arc);
			BallL.Y = S * SpotY * (1.f - 2.f * Across);
			break;
		case EBBHandle::BehindBack:
			// Around the hips: wide on the way back and forth, clear of the legs
			BallL.X = SpotX - (SpotX + 34.f) * Arc;
			BallL.Y = S * (SpotY * FMath::Cos(PI * Across) + 14.f * FMath::Sin(2.f * PI * Across));
			break;
		}
	}
	OutBallLocal = BallL;

	FBBPose P;
	P.Pelvis = -12.f - 3.f * K * FMath::Abs(FMath::Sin(GaitPhase)) - (bCrossover ? 6.f * FMath::Sin(PI * D.Flight) : 0.f);
	P.Lean = 14.f + 6.f * K + 24.f * BiteCurve(BiteTime);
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
		const bool bFollow = D.bInHand || (bCrossover && Handle != EBBHandle::Crossover); // hidden moves are guided by the hands
		const FVector Contact = bFollow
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

	// --- 2. Ball ---
	const FVector BallLocal = FMath::Lerp(BallBlendFrom, Source == 2 ? DribbleBall : ToLocal(P, HeldBall(P)), Alpha);
	LastBallLocal = BallLocal;
	bLastBallHeld = bBallHeld;

	const FTransform& X = GetActorTransform();
	if (bBallHeld && Ball && !CharacterAnim->HasMocap())
	{
		const FVector BallW = X.TransformPosition(BallLocal);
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

	// --- 3. Body ---
	FVector Feet[2] = { FootOffset[0], FootOffset[1] };
	if (bCrossover && Handle == EBBHandle::BetweenLegs)
	{
		// Ball-side foot back, the other one forward: opens the gap for the ball
		const float Open = 28.f * FMath::Sin(PI * FMath::Clamp(CrossU, 0.f, 1.f));
		Feet[0].X += DribbleSide * Open;
		Feet[1].X -= DribbleSide * Open;
	}
	FVector WristOut[2], ElbowOut[2];
	Figure->Apply(X, P, Feet, WristOut, ElbowOut);
	CharacterAnim->UpdateBody(Dt, MakeAnimInput(P.FootLift), WristOut, ElbowOut);
}

void ABBShooter::UpdateCamera()
{
	const FVector Rim = Hoop->GetRimCenter();
	const FVector Me = GetActorLocation();
	// Follows the player at a fixed offset, but stays inside the room
	const FVector Offset = FRotator(0.f, CameraOrbit, 0.f).RotateVector(FVector(-CameraDistance, CameraSide, CameraHeight));
	FVector Eye = GetActorTransform().TransformPosition(Offset);
	if (bInGym)
	{
		const FTransform& Court = Hoop->GetActorTransform();
		Eye = Court.TransformPosition(BBGym::CameraBounds().GetClosestPointTo(Court.InverseTransformPosition(Eye)));
	}
	Camera->SetWorldLocation(Eye);

	// Seen from the side or the front the rim is out of the picture: look at the player
	const float Ahead = CameraLookAhead * FMath::Max(FMath::Cos(FMath::DegreesToRadians(CameraOrbit)), 0.f);
	FVector LookAt = FMath::Lerp(Me, Rim, Ahead);
	LookAt.Z = CameraLookHeight + Me.Z;
	Camera->SetWorldRotation((LookAt - Camera->GetComponentLocation()).Rotation());
	Camera->SetFieldOfView(CameraFov);
}
