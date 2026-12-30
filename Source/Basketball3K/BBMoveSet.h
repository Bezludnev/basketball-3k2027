#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "BBMoveSet.generated.h"

class UAnimSequence;
class USkeletalMesh;

/** A moving dribble: a clip and the part of it to loop (raw mocap takes have run-ups and stops). */
USTRUCT(BlueprintType)
struct FBBDribbleMove
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Dribble")
	TSoftObjectPtr<UAnimSequence> Clip;

	/** Start, end seconds of the loop. 0,0 = whole clip. */
	UPROPERTY(EditAnywhere, Category = "Dribble")
	FVector2D Window = FVector2D::ZeroVector;

	/** Play it left/right mirrored (a shuffle to the left becomes a shuffle to the right, hands swapped). */
	UPROPERTY(EditAnywhere, Category = "Dribble")
	bool bMirror = false;
};

/**
 * Which animations the player uses and how they are timed. Swapping the move set (CMU, Mixamo...)
 * changes the animations without touching code or recompiling.
 *
 * Where it comes from (first found wins):
 *   1. -MoveSet=/Game/Path/DA_Name on the command line
 *   2. ABBShooter::MoveSetAsset
 *   3. the defaults of this class (the free mannequin + CMU mocap, see the .cpp)
 * Create assets with Tools/unreal/create_moveset.py or in the editor (Miscellaneous > Data Asset > BBMoveSet).
 */
UCLASS(BlueprintType)
class BASKETBALL3K_API UBBMoveSet : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UBBMoveSet();

	/** Body on the UE5 mannequin skeleton. */
	UPROPERTY(EditAnywhere, Category = "Character")
	TSoftObjectPtr<USkeletalMesh> Mesh;

	/** Used when Mesh is not imported on this PC. */
	UPROPERTY(EditAnywhere, Category = "Character")
	TSoftObjectPtr<USkeletalMesh> FallbackMesh;

	/** Standing without the ball (after a shot). Also the arms while moving without the ball when dribble clips drive the legs. */
	UPROPERTY(EditAnywhere, Category = "Locomotion")
	TSoftObjectPtr<UAnimSequence> Idle;

	/** Part of the idle clip to loop (start, end seconds), played back and forth so the loop has no seam. 0,0 = whole clip. */
	UPROPERTY(EditAnywhere, Category = "Locomotion")
	FVector2D IdleWindow = FVector2D::ZeroVector;

	UPROPERTY(EditAnywhere, Category = "Locomotion")
	TSoftObjectPtr<UAnimSequence> JogFwd;

	UPROPERTY(EditAnywhere, Category = "Locomotion")
	TSoftObjectPtr<UAnimSequence> JogBwd;

	UPROPERTY(EditAnywhere, Category = "Locomotion")
	TSoftObjectPtr<UAnimSequence> JogLeft;

	UPROPERTY(EditAnywhere, Category = "Locomotion")
	TSoftObjectPtr<UAnimSequence> JogRight;

	/** Root speed of the jog clips, cm/s (play rate is scaled to the actual speed). */
	UPROPERTY(EditAnywhere, Category = "Locomotion", meta = (ClampMin = "1"))
	float JogAnimSpeed = 380.f;

	/** Looping dribble in place. Hand contacts (where the ball is in a hand) are found in the clip automatically. */
	UPROPERTY(EditAnywhere, Category = "Dribble")
	TSoftObjectPtr<UAnimSequence> Dribble;

	/** Part of the dribble clip to loop (start, end seconds). 0,0 = whole clip. */
	UPROPERTY(EditAnywhere, Category = "Dribble")
	FVector2D DribbleWindow = FVector2D::ZeroVector;

	/**
	 * Dribbling on the move (whole body, replaces the jog clips). Each clip's travel direction and speed are measured at
	 * load time; while moving, the clip that travels most like the player is played, its rate matched to the speed.
	 */
	UPROPERTY(EditAnywhere, Category = "Dribble")
	TArray<FBBDribbleMove> DribbleMoves;

	/** Fastest / slowest play rate of a moving dribble when matching the ground speed. */
	UPROPERTY(EditAnywhere, Category = "Dribble", meta = (ClampMin = "0.1"))
	float DribbleMaxRate = 1.4f;

	UPROPERTY(EditAnywhere, Category = "Dribble", meta = (ClampMin = "0.1"))
	float DribbleMinRate = 0.7f;

	/** Speed above which the moving dribble clips take over from the dribble in place, cm/s. */
	UPROPERTY(EditAnywhere, Category = "Dribble", meta = (ClampMin = "0"))
	float DribbleMoveMinSpeed = 100.f;

	/** Cross-fade when the dribble clip changes (start/stop, change of direction), seconds. */
	UPROPERTY(EditAnywhere, Category = "Dribble", meta = (ClampMin = "0.01"))
	float DribbleSwitchBlend = 0.25f;

	/** Jump shot. The release is found in the clip (shooting hand at its highest). */
	UPROPERTY(EditAnywhere, Category = "Shot")
	TSoftObjectPtr<UAnimSequence> Shot;

	/** How much of the clip before the release is played (gather + rise), seconds. Skips long lead-ins. */
	UPROPERTY(EditAnywhere, Category = "Shot", meta = (ClampMin = "0.1"))
	float ShotLeadIn = 1.1f;

	/** How long the follow-through plays after the release at most, seconds. */
	UPROPERTY(EditAnywhere, Category = "Shot", meta = (ClampMin = "0.1"))
	float ShotFollowThrough = 1.3f;

	UPROPERTY(EditAnywhere, Category = "Shot", meta = (ClampMin = "0"))
	float ShotBlendIn = 0.2f;

	UPROPERTY(EditAnywhere, Category = "Shot", meta = (ClampMin = "0"))
	float ShotBlendOut = 0.35f;

	/** Layup: played instead of the jump shot when the shot is pressed on the move close to the rim. */
	UPROPERTY(EditAnywhere, Category = "Layup")
	TSoftObjectPtr<UAnimSequence> Layup;

	/** Farthest distance from the rim (on the floor) where a moving shot becomes a layup, cm. */
	UPROPERTY(EditAnywhere, Category = "Layup", meta = (ClampMin = "0"))
	float LayupMaxDistance = 350.f;

	/** Slowest speed that counts as "on the move" for a layup, cm/s. */
	UPROPERTY(EditAnywhere, Category = "Layup", meta = (ClampMin = "0"))
	float LayupMinSpeed = 120.f;

	/** How much of the layup clip before the release is played (last steps + take-off), seconds. */
	UPROPERTY(EditAnywhere, Category = "Layup", meta = (ClampMin = "0.1"))
	float LayupLeadIn = 1.2f;

	/** Where the release should happen, distance from the rim on the floor, cm: the clip's approach is scaled to end there. */
	UPROPERTY(EditAnywhere, Category = "Layup", meta = (ClampMin = "0"))
	float LayupReleaseDistance = 100.f;

	/** Launch angle of the layup, degrees (soft, high off the hand). */
	UPROPERTY(EditAnywhere, Category = "Layup", meta = (ClampMin = "20", ClampMax = "80"))
	float LayupLaunchAngle = 65.f;

	/** Loads the move set from the command line override, then Preferred, then the class defaults. */
	static const UBBMoveSet* Resolve(const TSoftObjectPtr<UBBMoveSet>& Preferred);
};
