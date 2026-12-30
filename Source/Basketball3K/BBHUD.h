#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "BBHUD.generated.h"

/** Canvas HUD: possessions, points, shot clock, bites, power meter, result message, controls. */
UCLASS()
class BASKETBALL3K_API ABBHUD : public AHUD
{
	GENERATED_BODY()

public:
	virtual void DrawHUD() override;

private:
	void DrawCentered(const FString& Text, float CenterX, float Y, const FLinearColor& Color, class UFont* Font, float Scale);
	/** Dark plate under a DrawCentered text with the same arguments. */
	void DrawBacking(const FString& Text, float CenterX, float Y, UFont* Font, float Scale);
};
