#include "BBGameMode.h"

#include "BBCourt.h"
#include "BBGym.h"
#include "BBHoop.h"
#include "BBHUD.h"
#include "BBShooter.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/SkyLight.h"
#include "Engine/TargetPoint.h"
#include "EngineUtils.h"

ABBGameMode::ABBGameMode()
{
	DefaultPawnClass = ABBShooter::StaticClass();
	HUDClass = ABBHUD::StaticClass();
}

AActor* ABBGameMode::ChoosePlayerStart_Implementation(AController* Player)
{
	// The map has no PlayerStart; the shooter re-positions itself relative to the hoop anyway.
	if (!SpawnPoint)
	{
		SpawnPoint = GetWorld()->SpawnActor<ATargetPoint>(FVector(420.f, 0.f, 0.f), FRotator(0.f, 180.f, 0.f));
	}
	return SpawnPoint;
}

void ABBGameMode::StartPlay()
{
	SpawnEnvironment();
	Super::StartPlay();
}

void ABBGameMode::SpawnEnvironment()
{
	UWorld* World = GetWorld();

	World->SpawnActor<ABBCourt>(FVector::ZeroVector, FRotator::ZeroRotator);
	World->SpawnActor<ABBHoop>(FVector::ZeroVector, FRotator::ZeroRotator);

	// Lighting only if the map has none (the default map is empty)
	if (TActorIterator<ADirectionalLight>(World))
	{
		return;
	}
	if (BBGym::IsAvailable())
	{
		BBGym::SpawnLighting(World);
	}
	else
	{
		// Outdoor court. Low sun: long shadows, zombie dusk.
		if (ADirectionalLight* Sun = World->SpawnActor<ADirectionalLight>(FVector(0.f, 0.f, 1000.f), FRotator(-14.f, 35.f, 0.f)))
		{
			if (UDirectionalLightComponent* L = Cast<UDirectionalLightComponent>(Sun->GetLightComponent()))
			{
				L->SetMobility(EComponentMobility::Movable);
				L->SetIntensity(8.f);
				L->SetAtmosphereSunLight(true);
			}
		}
		World->SpawnActor<ASkyAtmosphere>(FVector::ZeroVector, FRotator::ZeroRotator);
		if (ASkyLight* Sky = World->SpawnActor<ASkyLight>(FVector(0.f, 0.f, 500.f), FRotator::ZeroRotator))
		{
			if (USkyLightComponent* SL = Sky->GetLightComponent())
			{
				SL->SetMobility(EComponentMobility::Movable);
				SL->SetIntensity(1.f);
				SL->RecaptureSky();
			}
		}
	}
}
