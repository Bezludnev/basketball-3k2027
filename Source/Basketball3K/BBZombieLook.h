#pragma once

#include "CoreMinimal.h"

class USkeletalMeshComponent;

/** Turns a body into a zombie at runtime: rotten tint on its own materials and glowing eyes. */
namespace BBZombieLook
{
	/** The body is the player sculpted in Blender (Tools/unreal/import_gym.py), not the plain mannequin. */
	bool IsSculpted(const USkeletalMeshComponent* Body);

	/** Mannequin: tints everything. Sculpted player: only the helmet and the skin, the suit and shoes stay. */
	void Dress(USkeletalMeshComponent* Body, const FLinearColor& Tint, const FLinearColor& Eyes);
}
