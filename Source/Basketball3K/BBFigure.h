#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "BBFigure.generated.h"

class USceneComponent;
class UStaticMeshComponent;

/**
 * One frame of the procedural body pose. Upper-body values live in the "torso frame":
 * relative to the pelvis, before the forward lean is applied (X = forward, Y = right, Z = up).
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

/** Geometry shared by the poses and the figure. Local space: X = forward, Y = right, Z = up, origin on the floor. */
namespace BBFig
{
	constexpr float PelvisHeight = 95.f;
	constexpr float HandThick = 2.5f, PalmCenter = 8.f;

	/** Finger direction and palm normal of a hand. PalmSide = palm normal at Roll 0. */
	void HandFrame(float AngleDeg, const FVector& PalmSide, float Roll, FVector& OutDir, FVector& OutPalm);

	/** Forward lean around the pelvis (positive = top goes forward). */
	FVector Lean(const FVector& RelToPelvis, float Deg);

	/** Center of the ball held in the right hand (torso frame). */
	FVector HeldBall(const FBBPose& P);

	/** Torso frame -> local space. */
	FVector ToLocal(const FBBPose& P, const FVector& TorsoRel);

	/**
	 * Procedural gait: advances Phase with the distance travelled, feet swing along LocalVel.
	 * OutFeet: 0 = left, 1 = right, Z = step lift.
	 */
	void Gait(float Dt, const FVector& LocalVel, float MaxSpeed, float& Phase, FVector (&OutFeet)[2]);
}

struct FBBFigureColors
{
	FLinearColor Jersey = FLinearColor::White;
	FLinearColor Shorts = FLinearColor::Gray;
	FLinearColor Skin = FLinearColor::Gray;
	FLinearColor Shoes = FLinearColor::Black;
	FLinearColor Eyes = FLinearColor::Yellow;
};

/**
 * Figure built from engine primitives, driven by FBBPose. Shown when the mannequin is not imported. With the mannequin
 * it stays hidden and only solves the arms: its wrist/elbow points are the targets of the skeletal arm IK.
 */
UCLASS(ClassGroup = (Basketball3K))
class BASKETBALL3K_API UBBFigureComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	void Build(USceneComponent* Parent, const FBBFigureColors& Colors);
	void SetFigureVisible(bool bVisible);

	/** Places the parts. X = figure space -> world. Outputs the arm targets in figure space (0 = left, 1 = right). */
	void Apply(const FTransform& X, const FBBPose& P, const FVector (&FootOffset)[2], FVector (&OutWrist)[2], FVector (&OutElbow)[2]);

private:
	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> Parts;
};
