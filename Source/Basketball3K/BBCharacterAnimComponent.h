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

/** Which shot clip PlayShot starts. */
enum class EBBShotKind : uint8
{
	JumpShot,
	Layup
};

/** Timing of a started shot, relative to its start. */
struct FBBShotTiming
{
	float ReleaseAt = 0.f;
	float EndAt = 0.f;
	EBBShotKind Kind = EBBShotKind::JumpShot;
	/** Floor travel of the clip from its start to the release, actor space, cm (layup approach; ~0 for a jump shot). */
	FVector Travel = FVector::ZeroVector;
};

/** A dribble clip (or the looped part of it) with what was measured in it at load time. */
struct FBBDribbleClip
{
	UAnimSequence* Seq = nullptr;
	float Start = 0.f;  // loop window in clip time
	float End = 1.f;
	bool bMirror = false; // played left/right mirrored
	TArray<FBBContact> Contacts;            // inside the window, clip time (hands already swapped when mirrored)
	FVector Velocity = FVector::ZeroVector; // average floor travel, actor space, cm/s
	float Speed = 0.f;

	float Length() const { return End - Start; }
};

/**
 * Skeletal character animation: the mannequin, its locomotion, the basketball mocap (dribble in place and on the move,
 * jump shot, layup) and keeping the held ball in sync with the hands. Knows nothing about the rules (meter, attempts,
 * scoring): the owner passes the state in FBBAnimFrameInput.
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
	bool HasLayup() const { return bMocap && McLayup != nullptr; }
	const UBBMoveSet* GetMoveSet() const { return MoveSet; }

	/** Body animation for this frame (dribble clip choice, locomotion, procedural arm IK). Wrist/elbow targets in actor space. */
	void UpdateBody(float Dt, const FBBAnimFrameInput& In, const FVector (&WristLocal)[2], const FVector (&ElbowLocal)[2]);

	/** Places the held ball from the current dribble clip's contacts (mocap only). Call after UpdateBody. */
	void UpdateBall(float Dt, ABBBall* Ball, const FBBAnimFrameInput& In, float FloorZ);

	/** Starts a shot clip. False without mocap (the owner keeps its procedural timeline). */
	bool PlayShot(EBBShotKind Kind, FBBShotTiming& Out);
	void StopShot();

	/** Floor travel of the playing shot clip since the last call, actor space, cm. ShotTime = time since PlayShot. */
	FVector TakeShotRootMotion(float ShotTime);

private:
	UBBAnimInstance* GetAnim() const;
	FVector PalmWorld(int32 Hand) const;
	FVector ShotHoldBallWorld() const;
	void SetupMocap();
	bool AnalyseDribble(UAnimSequence* Seq, FVector2D Window, bool bMirror, FBBDribbleClip& Out);
	float AlignedTime(const FBBDribbleClip& From, float FromTime, const FBBDribbleClip& To) const;
	FVector MeshToActor(const FVector& V) const;
	int32 PickDribbleClip(const FBBAnimFrameInput& In) const;
	void SwitchDribble(int32 NewClip);
	void UpdateShotFacing();
	float IdleTime() const;

	UPROPERTY()
	TObjectPtr<USkeletalMeshComponent> Body;

	UPROPERTY()
	TObjectPtr<const UBBMoveSet> MoveSet;

	UPROPERTY()
	TObjectPtr<UAnimSequence> AnimIdle;

	UPROPERTY()
	TArray<TObjectPtr<UAnimSequence>> AnimJog; // Fwd, Bwd, Left, Right (fallback without mocap)

	UPROPERTY()
	TObjectPtr<UAnimSequence> McShot;

	UPROPERTY()
	TObjectPtr<UAnimSequence> McLayup;

	/** Keeps every loaded dribble clip alive (FBBDribbleClip holds raw pointers). */
	UPROPERTY()
	TArray<TObjectPtr<UAnimSequence>> LoadedDribbleClips;

	bool bSkeletal = false;
	bool bMocap = false;
	float ArmIKAlpha = 1.f;

	// Dribble clips: [0] = in place, then the moving ones
	TArray<FBBDribbleClip> Dribbles;
	int32 Cur = 0;            // clip that drives the body and the ball
	int32 Prev = INDEX_NONE;  // clip fading out after a switch
	float CurTime = 0.f, PrevTime = 0.f, CurRate = 1.f, PrevRate = 1.f;
	float Fade = 1.f;         // 0 -> 1 over DribbleSwitchBlend
	float SinceSwitch = 10.f;
	bool bReblendBall = false;
	float IdleClock = 0.f;
	float IdleWeight = 0.f;

	// Shots (analysed once in SetupMocap)
	struct FShotClip
	{
		float Start = 0.f;    // clip time where our shot starts (the clips have long lead-ins)
		float Release = 0.5f; // clip time of the release
		FTransform Fix = FTransform::Identity;

		// Layup: the body is kept facing the rim every frame and the clip's travel moves the player.
		// Sampled from Start every SampleDt: root fix per sample and accumulated floor travel (actor space).
		bool bFaceLock = false;
		float SampleDt = 1.f / 30.f;
		TArray<FTransform> Fixes;
		TArray<FVector> Travel;
	};
	void BuildFaceLock(UAnimSequence* Seq, FShotClip& Info) const;
	static int32 SampleIndex(const FShotClip& Info, float ShotTime, float& OutAlpha);
	FShotClip ShotInfo, LayupInfo;
	UAnimSequence* PlayingShot = nullptr;
	const FShotClip* PlayingInfo = nullptr;
	float PlayingTime = 0.f;
	float LastRootMotionTime = 0.f;

	// Held ball
	FVector LastContactBall = FVector::ZeroVector; // actor space
	bool bHaveContactBall = false;
	FVector BallFromWorld = FVector::ZeroVector; // blend start when the ball (re)enters the hands
	float BallFromAlpha = 1.f;
	bool bPrevHeld = false;
};
