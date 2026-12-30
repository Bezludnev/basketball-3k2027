#pragma once

#include "CoreMinimal.h"
#include "BBFigure.h"
#include "GameFramework/Pawn.h"
#include "BBShooter.generated.h"

class ABBBall;
class ABBHoop;
class ABBZombie;
class UBBCharacterAnimComponent;
class UBBMoveSet;
struct FBBAnimFrameInput;
class UCameraComponent;
class USkeletalMeshComponent;

enum class EBBShotState : uint8
{
	Ready,     // ball in hands, power meter running
	Shooting,  // shot animation before release
	InFlight,  // ball released, waiting for result
	Result,    // short pause showing SCORE / MISS
	GameOver   // all possessions used
};

/** Dribble moves: change hands and cut to the other side. */
enum class EBBHandle : uint8
{
	Crossover,   // in front of the body: quick, but the ball can be knocked away
	BetweenLegs, // protected, small cut
	BehindBack   // protected, slow, big cut; fools a defender that only just started to move
};

struct FBBHandleSpec
{
	float Time;       // hand to hand, seconds
	float Cut;        // sideways burst, cm/s
	float BeatSpeed;  // the defender falls when it moves the other way faster than this, cm/s
	float FreezeTime; // otherwise it hesitates this long, seconds
	bool bProtected;  // the ball can't be stolen during the move
};

/**
 * The player's zombie and the rules of the 1-on-1: input, movement, dribble moves, bites, shot clock, shot, score.
 * The body lives in UBBCharacterAnimComponent (mannequin + mocap) and UBBFigureComponent (primitives), the opponent in
 * ABBZombie.
 * Xbox gamepad: left stick = move (dribbling), right stick flick to the free hand = crossover, up = between the legs,
 * down = behind the back, B = bite, X (or A) = shoot (timing on the power meter), Menu = restart.
 * Keyboard fallback: WASD = move, Q / E / C = the same three moves, F = bite, SPACE = shoot, R = restart.
 */
UCLASS()
class BASKETBALL3K_API ABBShooter : public APawn
{
	GENERATED_BODY()

public:
	ABBShooter();

	virtual void Tick(float DeltaSeconds) override;

	/** New game from the first possession. */
	void ResetGame();

	// --- read by the HUD ---
	int32 GetAttempts() const { return Attempts; }
	int32 GetMade() const { return Made; }
	int32 GetMaxAttempts() const { return MaxAttempts; }
	const TArray<bool>& GetHistory() const { return History; }
	EBBShotState GetState() const { return State; }
	float GetMeter() const;
	float GetSweetSpot() const { return SweetSpot; }
	/** The zones shrink when the zombie is in the face. */
	float GetGreenHalfWidth() const { return GreenHalfWidth / GetContestPenalty(); }
	float GetYellowHalfWidth() const { return YellowHalfWidth / GetContestPenalty(); }
	float GetContest() const;
	int32 GetScore() const { return Score; }
	float GetShotClock() const { return ShotClock; }
	int32 GetBitesLeft() const { return BitesLeft; }
	int32 GetMaxBites() const { return BitesPerPossession; }
	bool CanBite() const;
	ABBZombie* GetZombie() const { return Zombie; }
	bool IsMessageGood() const { return bMessageGood; }
	float GetShotDistance() const { return CurrentDistance; }
	bool IsGamepadActive() const { return bGamepadActive; }
	const FString& GetMessage() const { return Message; }
	float GetMessageAge() const;

protected:
	virtual void BeginPlay() override;

	/** Possessions in a game. */
	UPROPERTY(EditAnywhere, Category = "Rules")
	int32 MaxAttempts = 5;

	/** Time to shoot, seconds. */
	UPROPERTY(EditAnywhere, Category = "Rules")
	float ShotClockTime = 24.f;

	/** Bites per possession (refilled with the shot clock). */
	UPROPERTY(EditAnywhere, Category = "Rules")
	int32 BitesPerPossession = 2;

	/** How long a bitten zombie is out of the play, seconds. */
	UPROPERTY(EditAnywhere, Category = "Rules")
	float BiteStunTime = 2.5f;

	/** Shot in the face: the zones on the meter get 1 + this times narrower and the error as much bigger. */
	UPROPERTY(EditAnywhere, Category = "Rules")
	float ContestPenalty = 2.5f;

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

	/** Animations to use. Empty = the defaults of UBBMoveSet. -MoveSet=/Game/... on the command line overrides it. */
	UPROPERTY(EditAnywhere, Category = "Character")
	TSoftObjectPtr<UBBMoveSet> MoveSetAsset;

	/** How much of a zombie the posture is: 0 = straight, 1 = slouched with the head hanging. */
	UPROPERTY(EditAnywhere, Category = "Character")
	float Slouch = 1.f;

	/** Camera behind the player, cm: far enough to see the whole body and the dribble. */
	UPROPERTY(EditAnywhere, Category = "Camera")
	float CameraDistance = 560.f;

	/** To the right of the player, cm. */
	UPROPERTY(EditAnywhere, Category = "Camera")
	float CameraSide = 240.f;

	UPROPERTY(EditAnywhere, Category = "Camera")
	float CameraHeight = 250.f;

	/** Turns the camera around the player, degrees (180 = from the front). */
	UPROPERTY(EditAnywhere, Category = "Camera")
	float CameraOrbit = 0.f;

	/** Height of the point the camera looks at, cm. */
	UPROPERTY(EditAnywhere, Category = "Camera")
	float CameraLookHeight = 160.f;

	/** Where the camera looks: 0 = at the player, 1 = at the rim. */
	UPROPERTY(EditAnywhere, Category = "Camera")
	float CameraLookAhead = 0.3f;

	UPROPERTY(EditAnywhere, Category = "Camera")
	float CameraFov = 70.f;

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

	/** Distance from the rim where a possession starts, cm (behind the three-point line). */
	UPROPERTY(EditAnywhere, Category = "Shot")
	float ShotDistance = 800.f;

	/** Running speed while dribbling, cm/s. The CMU dribble takes are walking pace (1.3-1.6 m/s): much faster makes the steps hurried. */
	UPROPERTY(EditAnywhere, Category = "Dribble")
	float MoveSpeed = 200.f;

	/** One bounce standing / at full speed, seconds. */
	UPROPERTY(EditAnywhere, Category = "Dribble")
	float DribblePeriodStand = 0.5f;

	UPROPERTY(EditAnywhere, Category = "Dribble")
	float DribblePeriodRun = 0.45f;

	/** Speed boost after a dribble move: the moment to blow past the defender. */
	UPROPERTY(EditAnywhere, Category = "Dribble")
	float BurstScale = 1.5f;

	UPROPERTY(EditAnywhere, Category = "Dribble")
	float BurstTime = 0.6f;

	/** Stick dead zone and the right-stick deflection that counts as a crossover flick. */
	UPROPERTY(EditAnywhere, Category = "Input")
	float StickDeadZone = 0.2f;

	UPROPERTY(EditAnywhere, Category = "Input")
	float FlickThreshold = 0.6f;

private:
	bool ResolveWorldRefs();
	void PlaceAtSpot();
	void HandleInput();
	void UpdateMovement(float Dt, const FVector2D& Stick);
	void UpdateDribble(float Dt);
	FBBPose DribblePose(FVector& OutBallLocal) const;
	void StartShot();
	void ReleaseBall();
	void StartHandle();
	void TryBite();
	void UpdateDefence(float Dt);
	float GetContestPenalty() const { return 1.f + ContestPenalty * GetContest(); }
	/** Hand that has the ball: +1 right, -1 left. */
	float BallSide() const;
	void ShowMessage(const TCHAR* Text, bool bGood);
	void StartPossession();
	void UpdateShot(float Dt);
	void UpdatePose(float Dt);
	void SetupSkeletal();
	FBBAnimFrameInput MakeAnimInput(float JumpLift) const;
	FBBPose ShotPose(float T) const;
	FBBPose IdlePose() const;
	void UpdateCamera();
	void FinishPossession(int32 Points, const TCHAR* Text);

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<USceneComponent> Root;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UCameraComponent> Camera;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UBBFigureComponent> Figure;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<USkeletalMeshComponent> Body;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UBBCharacterAnimComponent> CharacterAnim;

	bool bInGym = false;

	// Shot timeline used by UpdateShot (procedural defaults, replaced by the mocap clip)
	float ShotReleaseAt = 0.56f;
	float ShotEndAt = 1.5f;
	bool bLayupShot = false;
	float LayupTravelScale = 1.f;

	UPROPERTY()
	TObjectPtr<ABBBall> Ball;

	UPROPERTY()
	TObjectPtr<ABBHoop> Hoop;

	UPROPERTY()
	TObjectPtr<ABBZombie> Zombie;

	EBBShotState State = EBBShotState::Ready;
	int32 Attempts = 0;
	int32 Made = 0;
	int32 Score = 0;
	float ShotClock = 24.f;
	int32 BitesLeft = 2;
	float BiteTime = -1.f;      // >= 0 while the bite lunge plays
	float LockedContest = 0.f;  // at the shot button
	int32 ShotPoints = 2;
	bool bStolen = false;       // the zombie carries the ball until the next possession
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
	float CurrentDistance = 800.f;
	float GaitPhase = 0.f;
	FVector FootOffset[2] = { FVector::ZeroVector, FVector::ZeroVector }; // actor local, Z = step lift
	float DribbleU = 0.f;       // 0..1 bounce phase, 0 = ball in the hand
	float DribbleSide = 1.f;    // +1 right hand, -1 left hand
	bool bCrossover = false;    // a dribble move is playing
	bool bCrossRequested = false;
	EBBHandle Handle = EBBHandle::Crossover;
	EBBHandle RequestedHandle = EBBHandle::Crossover;
	float BurstLeft = 0.f;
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
	bool bMessageGood = false;
	float MessageWorldTime = -100.f;
};
