#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "BBCourt.generated.h"

/** Gym (or a plain floor when it is not imported) + court markings. Origin = point on the floor under the rim center, +X = into the court. */
UCLASS()
class BASKETBALL3K_API ABBCourt : public AActor
{
	GENERATED_BODY()

public:
	ABBCourt();

protected:
	virtual void BeginPlay() override;

private:
	void AddLine(const FVector2D& A, const FVector2D& B);
	void AddArc(const FVector2D& Center, float Radius, float FromDeg, float ToDeg, int32 Segments);

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<USceneComponent> Root;

	FLinearColor LineColor = FLinearColor(0.95f, 0.95f, 0.95f);
};
