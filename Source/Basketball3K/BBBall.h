#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "BBBall.generated.h"

class USphereComponent;
class UStaticMeshComponent;
class UPhysicalMaterial;

namespace BBBallDims
{
	constexpr float Radius = 12.f;  // size 7 ball, 24 cm
}

/** Basketball: physics sphere (size 7, 24 cm) + visual mesh. */
UCLASS()
class BASKETBALL3K_API ABBBall : public AActor
{
	GENERATED_BODY()

public:
	ABBBall();

	/** Kinematic: ball sits in the shooter's hands. */
	void Hold(const FVector& WorldLocation);
	/** Switch to physics and throw. */
	void Launch(const FVector& Velocity, const FVector& AngularVelocityDeg);

	bool HasTouchedHoop() const { return bTouchedHoop; }

protected:
	virtual void BeginPlay() override;

private:
	UFUNCTION()
	void OnBallHit(UPrimitiveComponent* HitComp, AActor* OtherActor, UPrimitiveComponent* OtherComp,
		FVector NormalImpulse, const FHitResult& Hit);

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<USphereComponent> Collision;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UStaticMeshComponent> Visual;

	UPROPERTY()
	TObjectPtr<UPhysicalMaterial> BouncyMaterial;

	bool bTouchedHoop = false;
};
