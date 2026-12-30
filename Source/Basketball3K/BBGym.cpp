#include "BBGym.h"

#include "BBUtils.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/SkyLight.h"
#include "Engine/SpotLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Components/SkyAtmosphereComponent.h"

namespace
{
	// Inside of the room between the pillars
	constexpr float BackX = -412.f, RearX = 2660.f, SideY = 1272.f, CeilingZ = 840.f, TrussZ = 730.f;

	struct FGymPart
	{
		const TCHAR* Name;
		bool bSolid;
		bool bShadow;
	};
	const FGymPart Parts[] = {
		{ TEXT("SM_Gym_Floor"), false, false },
		{ TEXT("SM_Gym_WallBack"), false, true },
		{ TEXT("SM_Gym_WallLeft"), false, true },
		{ TEXT("SM_Gym_WallRight"), false, true },
		{ TEXT("SM_Gym_WallRear"), false, true },
		{ TEXT("SM_Gym_Ceiling"), false, true },
		{ TEXT("SM_Gym_Trim"), false, true },
		{ TEXT("SM_Gym_Windows"), false, true },
		{ TEXT("SM_Gym_Slats"), false, true },
		{ TEXT("SM_Gym_Trusses"), false, true },
		{ TEXT("SM_Gym_Lamps"), false, false },
		{ TEXT("SM_Gym_Machine"), true, true },
		{ TEXT("SM_Gym_Rack"), true, true },
		{ TEXT("SM_Gym_Bench"), true, true },
		{ TEXT("SM_Gym_City"), false, false },
	};

	UStaticMesh* LoadPart(const TCHAR* Name)
	{
		return BB::LoadOptionalMesh(*FString::Printf(TEXT("/Game/Gym/%s.%s"), Name, Name));
	}
}

bool BBGym::IsAvailable()
{
	return LoadPart(TEXT("SM_Gym_Floor")) != nullptr;
}

FBox BBGym::CameraBounds()
{
	return FBox(FVector(BackX + 42.f, -SideY + 42.f, 60.f), FVector(RearX - 42.f, SideY - 42.f, 640.f));
}

void BBGym::Build(AActor* Owner, USceneComponent* Parent)
{
	for (const FGymPart& Part : Parts)
	{
		if (UStaticMesh* Mesh = LoadPart(Part.Name))
		{
			BB::AddMeshRaw(Owner, Parent, Mesh, FVector::ZeroVector, FRotator::ZeroRotator, FVector(1.f), Part.bSolid)
				->SetCastShadow(Part.bShadow);
		}
		else
		{
			UE_LOG(LogTemp, Warning, TEXT("[Basketball3K] Gym part %s is missing"), Part.Name);
		}
	}

	// Floor, walls and ceiling for the ball: plain boxes (the windows have no glass)
	constexpr float T = 40.f;
	const float MidX = (BackX + RearX) * 0.5f, LenX = RearX - BackX;
	BB::AddCollider(Owner, Parent, FVector(MidX, 0.f, -T * 0.5f), FVector(LenX + 2.f * T, 2.f * (SideY + T), T));
	BB::AddCollider(Owner, Parent, FVector(MidX, 0.f, CeilingZ + T * 0.5f), FVector(LenX + 2.f * T, 2.f * (SideY + T), T));
	BB::AddCollider(Owner, Parent, FVector(BackX - T * 0.5f, 0.f, CeilingZ * 0.5f), FVector(T, 2.f * SideY, CeilingZ));
	BB::AddCollider(Owner, Parent, FVector(RearX + T * 0.5f, 0.f, CeilingZ * 0.5f), FVector(T, 2.f * SideY, CeilingZ));
	for (const float S : { -1.f, 1.f })
	{
		BB::AddCollider(Owner, Parent, FVector(MidX, S * (SideY + T * 0.5f), CeilingZ * 0.5f), FVector(LenX, T, CeilingZ));
	}
}

void BBGym::SpawnLighting(UWorld* World)
{
	// Afternoon sun through the windows of the left wall, as in the scene
	if (ADirectionalLight* Sun = World->SpawnActor<ADirectionalLight>(FVector(0.f, 0.f, 1000.f), FVector(15.f, -30.f, -19.f).Rotation()))
	{
		if (UDirectionalLightComponent* L = Cast<UDirectionalLightComponent>(Sun->GetLightComponent()))
		{
			L->SetMobility(EComponentMobility::Movable);
			L->SetIntensity(12.f);
			L->SetLightColor(FLinearColor(1.f, 0.83f, 0.62f));
			L->SetAtmosphereSunLight(true);
		}
	}
	World->SpawnActor<ASkyAtmosphere>(FVector::ZeroVector, FRotator::ZeroRotator);
	if (ASkyLight* Sky = World->SpawnActor<ASkyLight>(FVector(0.f, 0.f, 500.f), FRotator::ZeroRotator))
	{
		if (USkyLightComponent* L = Sky->GetLightComponent())
		{
			L->SetMobility(EComponentMobility::Movable);
			L->SetIntensity(2.f);
			L->SetRealTimeCaptureEnabled(true);
		}
	}

	// The lamps of the scene: 5 rows of 3, warm. No shadows: the sun draws them, fifteen more shadow maps cost too much
	for (int32 Row = 0; Row < 5; ++Row)
	{
		for (int32 Col = -1; Col <= 1; ++Col)
		{
			ASpotLight* Lamp = World->SpawnActor<ASpotLight>(FVector(160.f + 400.f * Row, 750.f * Col, 660.f), FRotator(-90.f, 0.f, 0.f));
			if (USpotLightComponent* L = Lamp ? Cast<USpotLightComponent>(Lamp->GetLightComponent()) : nullptr)
			{
				L->SetMobility(EComponentMobility::Movable);
				L->SetIntensityUnits(ELightUnits::Candelas);
				L->SetIntensity(90.f);
				L->SetLightColor(FLinearColor(1.f, 0.84f, 0.66f));
				L->SetAttenuationRadius(1100.f);
				L->SetInnerConeAngle(20.f);
				L->SetOuterConeAngle(58.f);
				L->SetCastShadows(false);
			}
		}
	}

	// A narrow exposure range: the bright windows must not darken the players
	if (APostProcessVolume* Post = World->SpawnActor<APostProcessVolume>())
	{
		Post->bUnbound = true;
		FPostProcessSettings& S = Post->Settings;
		S.bOverride_AutoExposureMinBrightness = S.bOverride_AutoExposureMaxBrightness = true;
		S.AutoExposureMinBrightness = 0.8f;
		S.AutoExposureMaxBrightness = 1.2f;
	}
}
