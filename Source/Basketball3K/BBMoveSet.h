#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "BBMoveSet.generated.h"

class UAnimSequence;
class USkeletalMesh;

/**
 * Which animations the player uses and how they are timed. Swapping the move set (pack 09, CMU, Mixamo...)
 * changes the animations without touching code or recompiling.
 *
 * Where it comes from (first found wins):
 *   1. -MoveSet=/Game/Path/DA_Name on the command line
 *   2. ABBShooter::MoveSetAsset
 *   3. the defaults of this class (the free mannequin + mocap pack 09, see the .cpp)
 * Create assets with Tools/unreal/create_movesets.py or in the editor (Miscellaneous > Data Asset > BBMoveSet).
 */
UCLASS(BlueprintType)
class BASKETBALL3K_API UBBMoveSet : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UBBMoveSet();

	UPROPERTY(EditAnywhere, Category = "Character")
	TSoftObjectPtr<USkeletalMesh> Mesh;

	/** Standing without the ball (after a shot). */
	UPROPERTY(EditAnywhere, Category = "Locomotion")
	TSoftObjectPtr<UAnimSequence> Idle;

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

	/** Looping dribble. Hand contacts (where the ball is in a hand) are found in the clip automatically. */
	UPROPERTY(EditAnywhere, Category = "Dribble")
	TSoftObjectPtr<UAnimSequence> Dribble;

	/** Dribble clip play rate at full running speed (1 when standing). */
	UPROPERTY(EditAnywhere, Category = "Dribble", meta = (ClampMin = "0.1"))
	float DribbleRateAtRun = 1.25f;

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

	/** Loads the move set from the command line override, then Preferred, then the class defaults. */
	static const UBBMoveSet* Resolve(const TSoftObjectPtr<UBBMoveSet>& Preferred);
};
