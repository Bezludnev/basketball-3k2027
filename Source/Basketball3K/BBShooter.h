#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Pawn.h"
#include "BBShooter.generated.h"

class ABBBall;
class ABBHoop;
class UCameraComponent;
class USkeletalMeshComponent;
class UAnimSequence;
class UStaticMeshComponent;

enum class EBBShotState : uint8
{
	Ready,     // ball in hands, power meter running
	Shooting,  // shot animation before release
	InFlight,  // ball released, waiting for result
	Result,    // short pause showing SCORE / MISS
	GameOver   // all attempts used
};

/**
 * One frame of the procedural body pose. Upper-body values live in the "torso frame":
 * relative to the pelvis, before the forward lean is applied (X = to the hoop, Y = right, Z = up).
 */
struct FBBPose
{
	float Pelvis = 0.f;     // pelvis height offset, cm (negative = knees bent)
	float Lean = 2.f;       // torso forward lean, degrees
	float FootLift = 0.f;   // both feet off the floor, cm (jump)
	float HeelLift = 0.f;   // heels up, toes on the floor, cm
	FVector RWrist = FVector::ZeroVector;  // shooting hand wrist
	FVector LWrist = FVector::ZeroVector;  // guide hand wrist when it is off the ball
	float RAngle = 20.f;    // shooting hand finger direction in the X/Z plane, deg (0 = forward, 90 = up, 180 = back)
	float LAngle = 20.f;
	float RRoll = 0.f;      // 0 = palm faces the ball from the side, 1 = palm under the ball (set point) / on top (dribble)
	float LRoll = 0.f;
	float Sway = 0.f;       // upper body sideways shift, cm (+ = right)
	float Stance = 0.f;     // extra half-width between the feet, cm
	float Dribble = 0.f;    // 1 = dribbling arm setup (elbows back and out)
	float LOnBall = 1.f;    // 1 = guide hand on the ball, 0 = free (LWrist)

	static FBBPose Blend(const FBBPose& A, const FBBPose& B, float Alpha);
};

/** A span of a dribble clip where a hand is on the ball: catch (hand at its top) -> release (hand at its lowest). */
struct FBBContact
{
	float Start = 0.f;
	float End = 0.f;
	int32 Hand = 1; // 0 = left, 1 = right
};

/**
 * Player: a procedurally animated figure built from primitives (two-bone IK for arms and legs).
 * Xbox gamepad: left stick = move (dribbling), right stick flick left/right = crossover,
 * X (or A) = shoot (timing on the power meter), Menu = restart.
 * Keyboard fallback: WASD = move, Q = crossover, SPACE = shoot, R = restart.
 */
UCLASS()
class BASKETBALL3K_API ABBShooter : public APawn
{
	GENERATED_BODY()

public:
	ABBShooter();

	virtual void Tick(float DeltaSeconds) override;

	// --- read by the HUD ---
	int32 GetAttempts() const { return Attempts; }
	int32 GetMade() const { return Made; }
	int32 GetMaxAttempts() const { return MaxAttempts; }
	const TArray<bool>& GetHistory() const { return History; }
	EBBShotState GetState() const { return State; }
	float GetMeter() const;
	float GetSweetSpot() const { return SweetSpot; }
	float GetGreenHalfWidth() const { return GreenHalfWidth; }
	float GetYellowHalfWidth() const { return YellowHalfWidth; }
	float GetShotDistance() const { return CurrentDistance; }
	bool IsGamepadActive() const { return bGamepadActive; }
	const FString& GetMessage() const { return Message; }
	float GetMessageAge() const;

protected:
	virtual void BeginPlay() override;

	UPROPERTY(EditAnywhere, Category = "Shot")
	int32 MaxAttempts = 5;

	/** Launch angle, degrees. Higher = rainbow shot, softer entry. */
	UPROPERTY(EditAnywhere, Category = "Shot")
	float LaunchAngleDeg = 55.f;

	/** Speed error per unit of meter error (0.06 -> 0.1 meter off = 0.6% speed). */
	UPROPERTY(EditAnywhere, Category = "Shot")
	float SpeedErrorScale = 0.06f;

	UPROPERTY(EditAnywhere, Category = "Shot")
	float RandomYawErrorDeg = 0.3f;

	/** Backspin off the fingertips, deg/s (~1.7 rev/s). */
	UPROPERTY(EditAnywhere, Category = "Shot")
	float BackspinDegPerSec = 600.f;

	/** Use the UE5 mannequin (Content/Characters/Mannequins) with animations instead of the primitive figure. */
	UPROPERTY(EditAnywhere, Category = "Character")
	bool bUseSkeletalCharacter = true;

	/** Root speed of the jog animation, cm/s (play rate is scaled to the actual speed). */
	UPROPERTY(EditAnywhere, Category = "Character")
	float JogAnimSpeed = 380.f;

	/** Cross-fade time between idle / shot / catch poses, seconds. */
	UPROPERTY(EditAnywhere, Category = "Animation")
	float PoseBlendTime = 0.2f;

	UPROPERTY(EditAnywhere, Category = "Shot")
	float SweetSpot = 0.8f;

	UPROPERTY(EditAnywhere, Category = "Shot")
	float GreenHalfWidth = 0.06f;

	UPROPERTY(EditAnywhere, Category = "Shot")
	float YellowHalfWidth = 0.14f;

	/** Meter sweeps per second (0 -> 1 is one sweep). */
	UPROPERTY(EditAnywhere, Category = "Shot")
	float MeterSpeed = 1.2f;

	/** Start distance from the rim center on the floor, cm. 420 ~ free throw. */
	UPROPERTY(EditAnywhere, Category = "Shot")
	float ShotDistance = 420.f;

	/** Running speed while dribbling, cm/s. */
	UPROPERTY(EditAnywhere, Category = "Dribble")
	float MoveSpeed = 400.f;

	/** One bounce standing / at full speed, seconds. */
	UPROPERTY(EditAnywhere, Category = "Dribble")
	float DribblePeriodStand = 0.5f;

	UPROPERTY(EditAnywhere, Category = "Dribble")
	float DribblePeriodRun = 0.45f;

	/** Crossover bounce (hand to hand in front of the body), seconds. */
	UPROPERTY(EditAnywhere, Category = "Dribble")
	float CrossoverTime = 0.34f;

	/** Sideways burst on a crossover, cm/s. */
	UPROPERTY(EditAnywhere, Category = "Dribble")
	float CrossoverCut = 220.f;

	/** Stick dead zone and the right-stick deflection that counts as a crossover flick. */
	UPROPERTY(EditAnywhere, Category = "Input")
	float StickDeadZone = 0.2f;

	UPROPERTY(EditAnywhere, Category = "Input")
	float FlickThreshold = 0.6f;

private:
	void BuildBody();
	bool ResolveWorldRefs();
	void PlaceAtSpot();
	void HandleInput();
	void UpdateMovement(float Dt, const FVector2D& Stick);
	void UpdateDribble(float Dt);
	FBBPose DribblePose(FVector& OutBallLocal) const;
	void StartShot();
	void ReleaseBall();
	void UpdateShot(float Dt);
	void UpdatePose(float Dt);
	void SetupSkeletal();
	void SetupMocap();
	void UpdateMocap(float Dt);
	FVector PalmWorld(int32 Hand) const;
	FVector ShotHoldBallWorld() const;
	void UpdateSkeletal(float Dt, const FBBPose& P, const FVector (&WristLocal)[2], const FVector (&ElbowLocal)[2]);
	FBBPose ShotPose(float T) const;
	FBBPose IdlePose() const;
	void UpdateCamera();
	void FinishAttempt(bool bWasMade);
	void ResetGame();

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<USceneComponent> Root;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UCameraComponent> Camera;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> Parts;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<USkeletalMeshComponent> Body;

	UPROPERTY()
	TObjectPtr<UAnimSequence> AnimIdle;

	UPROPERTY()
	TArray<TObjectPtr<UAnimSequence>> AnimJog; // Fwd, Bwd, Left, Right

	bool bSkeletal = false;
	float ArmIKAlpha = 1.f;

	// Basketball mocap (Content/Mocap/Basketball, imported by Tools/unreal/import_mocap.py)
	UPROPERTY()
	TObjectPtr<UAnimSequence> McDribble;
	UPROPERTY()
	TObjectPtr<UAnimSequence> McShot;
	bool bMocap = false;
	TArray<FBBContact> DribbleContacts;
	float DribbleClipTime = 0.f;
	float McShotRelease = 0.5f;   // clip time of the release
	float McShotStart = 0.f;      // clip time where our shot starts (the clips have a long lead-in)
	FTransform DribbleFix = FTransform::Identity;
	FTransform ShotFix = FTransform::Identity;
	float McShotTime = -1.f;
	FVector LastContactBall = FVector::ZeroVector;
	bool bHaveContactBall = false;
	FVector BallFromWorld = FVector::ZeroVector; // blend start when the ball (re)enters the hands
	float BallFromAlpha = 1.f;
	bool bMocapPrevHeld = false;

	// Shot timeline used by UpdateShot (procedural defaults, replaced by the mocap clip)
	float ShotReleaseAt = 0.56f;
	float ShotEndAt = 1.5f;

	UPROPERTY()
	TObjectPtr<ABBBall> Ball;

	UPROPERTY()
	TObjectPtr<ABBHoop> Hoop;

	EBBShotState State = EBBShotState::Ready;
	int32 Attempts = 0;
	int32 Made = 0;
	TArray<bool> History;

	bool bBallHeld = true;
	float MeterClock = 0.f;
	float LockedMeter = 0.f;
	float AnimTime = -1.f;   // >= 0 while the shot animation plays
	float IdleClock = 0.f;
	float FlightTime = 0.f;
	float MadeTime = 0.f;
	float PrevBallZ = 0.f;
	bool bMadeThisShot = false;
	float ResultTimer = 0.f;

	// Movement / dribble
	FVector2D MoveInput = FVector2D::ZeroVector;
	FVector MoveVelocity = FVector::ZeroVector;
	float CurrentDistance = 420.f;
	float GaitPhase = 0.f;
	FVector FootOffset[2] = { FVector::ZeroVector, FVector::ZeroVector }; // actor local, Z = step lift
	float DribbleU = 0.f;       // 0..1 bounce phase, 0 = ball in the hand
	float DribbleSide = 1.f;    // +1 right hand, -1 left hand
	bool bCrossover = false;
	bool bCrossRequested = false;
	float CrossU = 0.f;
	bool bRightStickArmed = true;
	bool bGamepadActive = false;

	// Pose cross-fade between animation sources (idle with ball / shot / idle without ball)
	FBBPose LastPose;
	FBBPose BlendFrom;
	float BlendAlpha = 1.f;
	int32 PoseSource = -1;
	FVector LastBallLocal = FVector::ZeroVector;
	FVector BallBlendFrom = FVector::ZeroVector;
	bool bLastBallHeld = false;
	FQuat BallSpin = FQuat::Identity;
	FVector PrevBallWorld = FVector::ZeroVector;

	FString Message;
	float MessageWorldTime = -100.f;
};
