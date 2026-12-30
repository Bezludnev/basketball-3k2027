#pragma once

#include "CoreMinimal.h"
#include "BBAnimInstance.h"
#include "BBFigure.h"
#include "GameFramework/Actor.h"
#include "BBZombie.generated.h"

class UBBCharacterAnimComponent;
class USkeletalMeshComponent;

/** What the defender knows about the attacker each frame. */
struct FBBAttackView
{
	FVector PlayerLoc = FVector::ZeroVector;
	FVector Rim = FVector::ZeroVector;
	bool bLive = false;          // the attacker dribbles, the clock runs
	bool bShooting = false;      // jump shot / layup before the release
	bool bBallProtected = false; // the ball can't be knocked away right now (between the legs, behind the back)
};

/** How a dribble move worked on the defender. */
enum class EBBBeat : uint8
{
	None,    // too far away or already out of the play
	Frozen,  // hesitated for a moment
	Fallen   // was moving the wrong way: ankles broken
};

/**
 * Zombie defender for the 1-on-1. Shuffles to stay between the player and the rim, swings at the ball, puts its arms up
 * on a shot. A dribble move against its momentum drops it on the floor, a bite stops it for a while.
 *
 * Does not tick by itself: the player drives it with Advance, so rules and defender always see the same frame.
 */
UCLASS()
class BASKETBALL3K_API ABBZombie : public AActor
{
	GENERATED_BODY()

public:
	ABBZombie();

	/** New possession: on its feet at Location, looking at LookAt. */
	void StartPossession(const FVector& Location, const FVector& LookAt);

	/** One frame. Returns true when it knocks the ball away. */
	bool Advance(float Dt, const FBBAttackView& View);

	/**
	 * A dribble move that cuts towards CutDir (world, horizontal).
	 * BeatSpeed = how fast it must be moving the other way to fall, FreezeTime = hesitation otherwise.
	 */
	EBBBeat OnDribbleMove(const FVector& CutDir, float BeatSpeed, float FreezeTime);

	bool CanBeBitten(const FVector& From) const;
	void Bite(float StunTime);

	/** How much it bothers a shot from PlayerLoc: 0 = open, 1 = in the face. */
	float GetContest(const FVector& PlayerLoc, const FVector& Rim) const;

	/** Radius the player can't walk through, cm (0 when it lies on the floor). */
	float GetBodyRadius() const;

	/** The swing is coming: time to protect the ball. */
	bool IsWindingUp() const;

	/** Where it carries a stolen ball, world. */
	FVector GetCarryPoint() const;

protected:
	virtual void BeginPlay() override;

	/** Fastest shuffle, cm/s (the player dribbles at 200). */
	UPROPERTY(EditAnywhere, Category = "Defence")
	float MoveSpeed = 185.f;

	/** Distance it keeps from the player, cm. */
	UPROPERTY(EditAnywhere, Category = "Defence")
	float GuardGap = 115.f;

	/** How quickly it notices where the player goes, 1/s. Lower = slower brain. */
	UPROPERTY(EditAnywhere, Category = "Defence")
	float Awareness = 5.f;

	/** Farthest dribble move it reacts to, cm. */
	UPROPERTY(EditAnywhere, Category = "Defence")
	float FakeRange = 230.f;

	/** Farthest reach of the swing at the ball, cm. */
	UPROPERTY(EditAnywhere, Category = "Steal")
	float StealReach = 130.f;

	/** Time between raising the arm and the hit, seconds: the player's chance to protect the ball. */
	UPROPERTY(EditAnywhere, Category = "Steal")
	float SwingWindUp = 0.45f;

	/** Pause between swings, seconds (random in the range). */
	UPROPERTY(EditAnywhere, Category = "Steal")
	FVector2D SwingPause = FVector2D(2.5f, 4.5f);

	/** Farthest a player can bite it from, cm. */
	UPROPERTY(EditAnywhere, Category = "Bite")
	float BiteRange = 180.f;

	/** Full contest closer than X, none farther than Y, cm. */
	UPROPERTY(EditAnywhere, Category = "Contest")
	FVector2D ContestRange = FVector2D(110.f, 220.f);

private:
	enum class EState : uint8 { Guard, Swing, Frozen, Fallen, Bitten };

	void Enter(EState NewState, float Duration = 0.f);
	void Move(float Dt, const FBBAttackView& View);
	float FallAmount() const;
	FBBPose MakePose(const FBBAttackView& View, FBBBodyStyle& OutStyle) const;
	void Draw(float Dt, const FBBAttackView& View);

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<USceneComponent> Root;

	/** Between the root and the body: tips the whole zombie over when it falls. */
	UPROPERTY(VisibleAnywhere)
	TObjectPtr<USceneComponent> Tilt;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<USkeletalMeshComponent> Body;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UBBCharacterAnimComponent> CharacterAnim;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UBBFigureComponent> Figure;

	EState State = EState::Guard;
	float StateTime = 0.f;
	float StateLength = 0.f;
	bool bSwingDone = false;
	float SwingCooldown = 0.f;
	float FakeImmunity = 0.f; // does not hesitate again right after a move

	FVector SeenPlayer = FVector::ZeroVector; // delayed player position
	FVector Velocity = FVector::ZeroVector;
	float Clock = 0.f;
	float ArmsUp = 0.f;
	float GaitPhase = 0.f;
	FVector Feet[2] = { FVector::ZeroVector, FVector::ZeroVector };
	FBBPose Pose;
	FBBBodyStyle Style;
};
