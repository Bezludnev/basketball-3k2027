#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "BBGameMode.generated.h"

/** Builds the whole scene at runtime (court, hoop, lights), so any empty map works. */
UCLASS()
class BASKETBALL3K_API ABBGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	ABBGameMode();

	virtual void StartPlay() override;
	virtual AActor* ChoosePlayerStart_Implementation(AController* Player) override;

private:
	void SpawnEnvironment();

	UPROPERTY()
	TObjectPtr<AActor> SpawnPoint;
};
