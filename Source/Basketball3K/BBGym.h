#pragma once

#include "CoreMinimal.h"

class AActor;
class USceneComponent;
class UWorld;

/**
 * The indoor court from the Blender scene (Tools/blender/export_gym.py -> Tools/unreal/import_gym.py -> /Game/Gym).
 * Same space as ABBCourt: origin on the floor under the rim, +X into the court, cm.
 */
namespace BBGym
{
	/** The gym is imported on this PC. Otherwise the game plays on the outdoor court from primitives. */
	bool IsAvailable();

	/** Room, windows, city and props, plus simple colliders that keep the ball inside. */
	void Build(AActor* Owner, USceneComponent* Parent);

	/** Sun through the windows, daylight, ceiling lamps, exposure. */
	void SpawnLighting(UWorld* World);

	/** Where the camera may be: clear of the walls, pillars and lamps. */
	FBox CameraBounds();
}
