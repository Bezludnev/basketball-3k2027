#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimInstanceProxy.h"
#include "BBAnimInstance.generated.h"

class UAnimSequence;

/** Procedural posture laid over the clips (zombie slouch, bite lunge), degrees. */
struct FBBBodyStyle
{
	float SpineLean = 0.f;  // forward
	float SpineRoll = 0.f;  // to the right
	float HeadPitch = 0.f;  // chin down
	float HeadRoll = 0.f;   // ear to the right shoulder

	static FBBBodyStyle Blend(const FBBBodyStyle& A, const FBBBodyStyle& B, float Alpha)
	{
		FBBBodyStyle R;
		R.SpineLean = FMath::Lerp(A.SpineLean, B.SpineLean, Alpha);
		R.SpineRoll = FMath::Lerp(A.SpineRoll, B.SpineRoll, Alpha);
		R.HeadPitch = FMath::Lerp(A.HeadPitch, B.HeadPitch, Alpha);
		R.HeadRoll = FMath::Lerp(A.HeadRoll, B.HeadRoll, Alpha);
		return R;
	}
};

/**
 * Code-only animation for the skeletal player (no AnimBlueprint asset needed):
 *  - Base: two looping sequences blended by a weight (e.g. dribble in place <-> dribble run).
 *  - Action: a one-shot sequence (shot, crossover) blended over the base, with blend in/out.
 * Sequences are sampled and blended in a custom FAnimInstanceProxy::Evaluate.
 */
struct FBBAnimProxy : public FAnimInstanceProxy
{
	FBBAnimProxy() = default;
	explicit FBBAnimProxy(UAnimInstance* Instance) : FAnimInstanceProxy(Instance) {}

	virtual void PreUpdate(UAnimInstance* InAnimInstance, float DeltaSeconds) override;
	virtual bool Evaluate(FPoseContext& Output) override;

	UAnimSequence* BaseA = nullptr;
	UAnimSequence* BaseB = nullptr;
	float BaseTimeA = 0.f, BaseTimeB = 0.f, BaseBlend = 0.f;
	bool bMirrorA = false, bMirrorB = false;

	// Left/right mirroring: partner bone per compact bone (itself for centre bones)
	TArray<int32> MirrorPartner;
	int32 MirrorPartnerBones = -1;
	void BuildMirrorPartners(const FCompactPose& Pose);
	void SampleClip(UAnimSequence* Seq, float Time, bool bMirror, FPoseContext& Out);
	UAnimSequence* Action = nullptr;
	float ActionTime = 0.f, ActionWeight = 0.f;
	TMap<const UAnimSequence*, FTransform> Fixes;

	// Upper body layer (spine_01 and its children), time driven by the game (ball sync)
	UAnimSequence* Upper = nullptr;
	float UpperTime = 0.f, UpperWeight = 0.f;
	TArray<uint8> UpperMask; // per compact bone
	int32 UpperMaskBones = -1;

	FBBBodyStyle Style;
	void ApplyStyle(FCompactPose& Pose) const;

	// Arm IK (component space), index 0 = left, 1 = right
	float ArmIKAlpha = 0.f;
	FVector WristTargetCS[2];
	FVector ElbowTargetCS[2];
};

UCLASS(Transient, NotBlueprintable)
class BASKETBALL3K_API UBBAnimInstance : public UAnimInstance
{
	GENERATED_BODY()

public:
	/** Base loops (B may be null). Both loop; their phases are kept in sync (normalized time). */
	void SetBase(UAnimSequence* A, UAnimSequence* B, float BlendToB, float PlayRate = 1.f);
	/**
	 * Base at explicit times chosen by the game (each clip its own clock; used for mocap whose contacts drive the ball).
	 * bMirror plays a clip left/right mirrored (e.g. a shuffle to the left used for moving right).
	 */
	void SetBaseAt(UAnimSequence* A, float TimeA, UAnimSequence* B, float TimeB, float BlendToB, bool bMirrorA = false, bool bMirrorB = false);
	void PlayAction(UAnimSequence* Seq, float BlendIn = 0.15f, float BlendOut = 0.25f, float PlayRate = 1.f, float StartTime = 0.f);
	void StopAction(float BlendOut = 0.2f);

	/** Root correction for a clip (mocap captured facing another way / off-centre). Applied after root XY is removed. */
	void SetClipFix(const UAnimSequence* Seq, const FTransform& Fix);

	/** Upper body (spine_01 branch) from Seq at an explicit time, blended over the base by Weight. */
	void SetUpper(UAnimSequence* Seq, float Time, float Weight);

	/** Two-bone IK for both arms in component space (wrist = hand bone origin). Alpha 0 = pure animation. */
	void SetArmIK(float Alpha, const FVector& WristL, const FVector& ElbowL, const FVector& WristR, const FVector& ElbowR);

	/** Posture added on top of the clips (before the arm IK). */
	void SetStyle(const FBBBodyStyle& InStyle) { Style = InStyle; }

	bool IsActionPlaying() const { return Action != nullptr && !bActionStopping; }
	float GetActionTime() const { return ActionTime; }
	float GetActionLength() const;
	/** Normalized 0..1 phase of the base loop. */
	float GetBasePhase() const { return BasePhase; }
	void SetBasePhase(float Phase) { BasePhase = FMath::Frac(Phase); }

protected:
	virtual void NativeUpdateAnimation(float DeltaSeconds) override;
	virtual FAnimInstanceProxy* CreateAnimInstanceProxy() override { return new FBBAnimProxy(this); }
	virtual void DestroyAnimInstanceProxy(FAnimInstanceProxy* InProxy) override { delete InProxy; }

private:
	friend struct FBBAnimProxy;

	UPROPERTY(Transient)
	TObjectPtr<UAnimSequence> BaseA;
	UPROPERTY(Transient)
	TObjectPtr<UAnimSequence> BaseB;
	UPROPERTY(Transient)
	TObjectPtr<UAnimSequence> Action;

	float BaseBlend = 0.f;
	float BaseRate = 1.f;
	float BasePhase = 0.f;
	bool bBaseExplicit = false;
	float BaseTimeA = 0.f;
	float BaseTimeB = 0.f;
	bool bBaseMirrorA = false;
	bool bBaseMirrorB = false;

	float ActionTime = 0.f;
	float ActionRate = 1.f;
	float ActionWeight = 0.f;
	float ActionBlendIn = 0.15f;
	float ActionBlendOut = 0.25f;
	bool bActionStopping = false;

	FBBBodyStyle Style;
	float ArmIKAlpha = 0.f;
	FVector WristTargetCS[2];
	FVector ElbowTargetCS[2];

	UPROPERTY(Transient)
	TObjectPtr<UAnimSequence> Upper;

	TMap<const UAnimSequence*, FTransform> ClipFixes;
	float UpperTime = 0.f;
	float UpperWeight = 0.f;
};
