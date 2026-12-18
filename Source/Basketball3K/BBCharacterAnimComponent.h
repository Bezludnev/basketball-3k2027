#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "BBClipAnalysis.h"
#include "BBCharacterAnimComponent.generated.h"

class ABBBall;
class UAnimSequence;
class UBBAnimInstance;
class UBBMoveSet;
class USkeletalMeshComponent;

/** What the gameplay tells the animation each frame. */
struct FBBAnimFrameInput
{
	FVector LocalVelocity = FVector::ZeroVector; // actor space, cm/s
	float MaxMoveSpeed = 400.f;                  // full running speed, cm/s
	bool bBallHeld = true;
	bool bShooting = false;   // the shot animation is playing
	bool bDribbling = false;  // ball in the hands, ready to shoot, not shooting
	float JumpLift = 0.f;     // procedural jump height, cm (ignored when mocap drives the body)
};

/**
 * Skeletal character animation: the mannequin, its locomotion, the basketball mocap (dribble + shot) and keeping
 * the held ball in sync with the hands. Knows nothing about the rules (meter, attempts, scoring): the owner
 * passes the state in FBBAnimFrameInput.
 *
 * Does not tick by itself: the owner calls UpdateBody and then UpdateBall from its own tick, which runs in
 * TG_PostUpdateWork so the ball is placed from this frame's final hand bones.
 */
UCLASS(ClassGroup = (Basketball3K))
class BASKETBALL3K_API UBBCharacterAnimComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UBBCharacterAnimComponent();

	/** Loads the mesh and the clips of MoveSet onto Body and analyses the mocap. Returns false if the mannequin is missing. */
	bool Setup(USkeletalMeshComponent* InBody, const UBBMoveSet* InMoveSet);

	bool IsSkeletal() const { return bSkeletal; }
	/** Mocap dribble + shot available: the clips drive the arms and the ball. */
	bool HasMocap() const { return bMocap; }

	/** Locomotion blend and procedural arm IK. Wrist/elbow targets are in actor space (used without mocap). */
	void UpdateBody(float Dt, const FBBAnimFrameInput& In, const FVector (&WristLocal)[2], const FVector (&ElbowLocal)[2]);

	/** Advances the dribble clip and places the held ball (mocap only). Call after UpdateBody. */
	void UpdateBall(float Dt, ABBBall* Ball, const FBBAnimFrameInput& In, float FloorZ);

	/** Starts the shot clip. Out: release and end times relative to the start, seconds. False without mocap. */
	bool PlayShot(float& OutReleaseAt, float& OutEndAt);
	void StopShot();

private:
	UBBAnimInstance* GetAnim() const;
	FVector PalmWorld(int32 Hand) const;
	FVector ShotHoldBallWorld() const;
	void SetupMocap();

	UPROPERTY()
	TObjectPtr<USkeletalMeshComponent> Body;

	UPROPERTY()
	TObjectPtr<const UBBMoveSet> MoveSet;

	UPROPERTY()
	TObjectPtr<UAnimSequence> AnimIdle;

	UPROPERTY()
	TArray<TObjectPtr<UAnimSequence>> AnimJog; // Fwd, Bwd, Left, Right

	UPROPERTY()
	TObjectPtr<UAnimSequence> McDribble;

	UPROPERTY()
	TObjectPtr<UAnimSequence> McShot;

	bool bSkeletal = false;
	bool bMocap = false;
	float ArmIKAlpha = 1.f;

	// Mocap analysis (done once in SetupMocap)
	TArray<FBBContact> DribbleContacts;
	float McShotRelease = 0.5f;   // clip time of the release
	float McShotStart = 0.f;      // clip time where our shot starts (the clips have a long lead-in)
	FTransform DribbleFix = FTransform::Identity;
	FTransform ShotFix = FTransform::Identity;

	// Held ball
	float DribbleClipTime = 0.f;
	FVector LastContactBall = FVector::ZeroVector;
	bool bHaveContactBall = false;
	FVector BallFromWorld = FVector::ZeroVector; // blend start when the ball (re)enters the hands
	float BallFromAlpha = 1.f;
	bool bPrevHeld = false;
};
