#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "BBHoop.generated.h"

class UStaticMesh;

// Real-world dimensions in cm (FIBA-ish).
namespace BBHoopDims
{
	constexpr float RimHeight = 305.f;
	constexpr float RimInnerRadius = 22.86f;  // 45.72 cm inner diameter
	constexpr float RimTubeRadius = 1.0f;
	constexpr float RimToBoard = 15.f;        // gap between board and rim
	constexpr int32 RimColliderCount = 32;
}

/** Backboard + pole + rim. The rim faces the actor's +X. Rim collision = ring of small spheres. */
UCLASS()
class BASKETBALL3K_API ABBHoop : public AActor
{
	GENERATED_BODY()

public:
	ABBHoop();

	FVector GetRimCenter() const;
	static float GetRimRingRadius() { return BBHoopDims::RimInnerRadius + BBHoopDims::RimTubeRadius; }

protected:
	virtual void BeginPlay() override;

private:
	void BuildRimColliders();
	void BuildGymHoop(UStaticMesh* Mesh);
	void BuildFallbackRimAndNet();

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<USceneComponent> Root;
};
