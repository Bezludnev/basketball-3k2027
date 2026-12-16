#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Pawn.h"
#include "BBShooter.generated.h"

class ABBBall;
class ABBHoop;
class UCameraComponent;
class UStaticMeshComponent;

enum class EBBShotState : uint8
{
	Ready,     // ball in hands, power meter running
	Shooting,  // shot animation before release
	InFlight,  // ball released, waiting for result
	Result,    // short pause showing SCORE / MISS
	GameOver   // all attempts used
};

/**
 * Player: a procedurally animated figure built from primitives (two-bone IK for arms and legs).
 * SPACE = shoot (timing on the power meter), W/S = closer/farther, R = restart.
 */
UCLASS()
class BASKETBALL3K_API ABBShooter : public APawn
{
	GENERATED_BODY()

public:
	ABBShooter();

	virtual void Tick(float DeltaSeconds) override;

	// --- read by the HUD ---
	int32 GetAttempts() const { return Attempts; }
	int32 GetMade() const { return Made; }
	int32 GetMaxAttempts() const { return MaxAttempts; }
	const TArray<bool>& GetHistory() const { return History; }
	EBBShotState GetState() const { return State; }
	float GetMeter() const;
	float GetSweetSpot() const { return SweetSpot; }
	float GetGreenHalfWidth() const { return GreenHalfWidth; }
	float GetYellowHalfWidth() const { return YellowHalfWidth; }
	float GetShotDistance() const { return ShotDistance; }
	const FString& GetMessage() const { return Message; }
	float GetMessageAge() const;

protected:
	virtual void BeginPlay() override;

	UPROPERTY(EditAnywhere, Category = "Shot")
	int32 MaxAttempts = 5;

	/** Launch angle, degrees. Higher = rainbow shot, softer entry. */
	UPROPERTY(EditAnywhere, Category = "Shot")
	float LaunchAngleDeg = 55.f;

	/** Speed error per unit of meter error (0.06 -> 0.1 meter off = 0.6% speed). */
	UPROPERTY(EditAnywhere, Category = "Shot")
	float SpeedErrorScale = 0.06f;

	UPROPERTY(EditAnywhere, Category = "Shot")
	float RandomYawErrorDeg = 0.3f;

	UPROPERTY(EditAnywhere, Category = "Shot")
	float SweetSpot = 0.8f;

	UPROPERTY(EditAnywhere, Category = "Shot")
	float GreenHalfWidth = 0.06f;

	UPROPERTY(EditAnywhere, Category = "Shot")
	float YellowHalfWidth = 0.14f;

	/** Meter sweeps per second (0 -> 1 is one sweep). */
	UPROPERTY(EditAnywhere, Category = "Shot")
	float MeterSpeed = 1.2f;

	/** Distance from the rim center on the floor, cm. 420 ~ free throw. */
	UPROPERTY(EditAnywhere, Category = "Shot")
	float ShotDistance = 420.f;

	UPROPERTY(EditAnywhere, Category = "Shot")
	float MinDistance = 240.f;

	UPROPERTY(EditAnywhere, Category = "Shot")
	float MaxDistance = 720.f;

	UPROPERTY(EditAnywhere, Category = "Shot")
	float DistanceStep = 60.f;

private:
	void BuildBody();
	bool ResolveWorldRefs();
	void PlaceAtSpot();
	void HandleInput();
	void StartShot();
	void ReleaseBall();
	void UpdateShot(float Dt);
	void UpdatePose();
	void UpdateCamera();
	void FinishAttempt(bool bWasMade);
	void ResetGame();

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<USceneComponent> Root;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UCameraComponent> Camera;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> Parts;

	UPROPERTY()
	TObjectPtr<ABBBall> Ball;

	UPROPERTY()
	TObjectPtr<ABBHoop> Hoop;

	EBBShotState State = EBBShotState::Ready;
	int32 Attempts = 0;
	int32 Made = 0;
	TArray<bool> History;

	bool bBallHeld = true;
	float MeterClock = 0.f;
	float LockedMeter = 0.f;
	float AnimTime = -1.f;   // >= 0 while the shot animation plays
	float IdleClock = 0.f;
	float FlightTime = 0.f;
	float MadeTime = 0.f;
	float PrevBallZ = 0.f;
	bool bMadeThisShot = false;
	float ResultTimer = 0.f;

	FString Message;
	float MessageWorldTime = -100.f;
};
