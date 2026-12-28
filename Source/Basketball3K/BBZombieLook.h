#pragma once

#include "CoreMinimal.h"

class USkeletalMeshComponent;

/** Turns the plain mannequin into a zombie at runtime: rotten tint on its own materials and glowing eyes. */
namespace BBZombieLook
{
	void Dress(USkeletalMeshComponent* Body, const FLinearColor& Tint, const FLinearColor& Eyes);
}
