#pragma once

#include "CoreMinimal.h"

class UAnimSequence;
struct FReferenceSkeleton;

/** A span of a dribble clip where a hand is on the ball: catch (hand at its top) -> release (hand at its lowest). */
struct FBBContact
{
	float Start = 0.f;
	float End = 0.f;
	int32 Hand = 1; // 0 = left, 1 = right
};

/**
 * Analysis of mocap clips on the UE5 mannequin skeleton, done once at load time.
 * Pure functions of the clip data (no actors, no world): the place for future unit tests.
 */
namespace BBClip
{
	/** Palm bone candidates per hand (0 = left, 1 = right), best first. */
	extern const TCHAR* const PalmBoneNames[2][2];

	int32 FindPalmBone(const FReferenceSkeleton& Ref, int32 Hand);

	/** Component-space bone position of a clip at time T (root XY locked like in the anim instance). */
	FVector ClipBoneCS(const UAnimSequence* Seq, const FReferenceSkeleton& Ref, int32 Bone, float T);

	/** Hand contacts in a dribble clip: each hand "top -> lowest point" stroke that ends low enough is a catch -> push. */
	TArray<FBBContact> FindContacts(const UAnimSequence* Seq);

	/** Facing + pelvis offset correction so the clip faces the mannequin's forward (+Y) and stands at the origin. */
	FTransform ComputeClipFix(const UAnimSequence* Seq, float T0, float T1);

	/** Release = shooting hand (0 = left, 1 = right) at its highest point (arm extended), a touch earlier. */
	float FindShotRelease(const UAnimSequence* Seq, int32 Hand = 1, float* OutPeakZ = nullptr);

	/** Same, for whichever hand goes higher (layups can be left-handed). */
	float FindShotReleaseAnyHand(const UAnimSequence* Seq, int32& OutHand);

	/** Root bone translation of the clip at time T (the capture's travel over the floor lives here). */
	FVector RootTranslation(const UAnimSequence* Seq, float T);

	/** Floor travel of the clip between T0 and T1 in mannequin component space, after the clip fix rotation. */
	FVector ClipTravel(const UAnimSequence* Seq, float T0, float T1, const FTransform& Fix);

	/**
	 * Ball between two hand contacts: from P0 down to the floor, bounce (restitution ~0.78), up into P1.
	 * S = time since the release, D = time between release and the next catch.
	 */
	FVector BounceBall(const FVector& P0, const FVector& P1, float S, float D, float FloorZ);
}
