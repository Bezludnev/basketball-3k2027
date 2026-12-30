#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Input/Reply.h"
#include "BBTuningPanel.generated.h"

class APlayerController;
class SScrollBox;
class SWidget;

/** One slider: a float or int32 UPROPERTY of a live object, found by name. */
struct FBBTunable
{
	const TCHAR* Section = nullptr;
	const TCHAR* Label = nullptr;
	TWeakObjectPtr<UObject> Object;
	FProperty* Property = nullptr;
	float Min = 0.f;
	float Max = 1.f;
	float Step = 0.1f;
	float Default = 0.f; // value in the code, before the saved one was applied
	bool bSaved = true;  // remembered between launches

	float Get() const;
	void Set(float Value);
	/** Name in the settings file. */
	FString Key() const;
};

/**
 * In-game settings panel: sliders over the UPROPERTYs of the player, the zombie and the world. Changes apply at once.
 * Tab (View on the gamepad) opens and closes it. Mouse drags the sliders; up / down and left / right (arrows, D-pad)
 * pick and change them while playing on.
 * Values that differ from the code are kept in Saved/Tuning.txt, so a new default in the code still gets through.
 *
 * To add a slider: make the value a UPROPERTY and add a line to Bind().
 */
UCLASS(ClassGroup = (Basketball3K))
class BASKETBALL3K_API UBBTuningPanel : public UActorComponent
{
	GENERATED_BODY()

public:
	UBBTuningPanel();

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

protected:
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
	APlayerController* GetPC() const;
	bool Bind();
	void Add(const TCHAR* Section, UObject* Object, FName Property, const TCHAR* Label, float Min, float Max, float Step, bool bSaved = true);
	void Load();
	void Save() const;

	void Open();
	void Close();
	TSharedRef<SWidget> BuildPanel();
	TSharedRef<SWidget> BuildRow(int32 Index);
	void HandleKeys(APlayerController* PC);

	// Slate callbacks, Index = slider
	float GetValue(int32 Index) const;
	void SetValue(float Value, int32 Index);
	FText GetValueText(int32 Index) const;
	FSlateColor GetRowColor(int32 Index) const;
	FReply OnResetOne(int32 Index);
	FReply OnResetAll();
	FReply OnRestart();

	TArray<FBBTunable> Tunables;
	TSharedPtr<SWidget> Panel; // valid while open
	TSharedPtr<SScrollBox> Scroll;
	TArray<TSharedPtr<SWidget>> Rows;
	int32 Selected = 0;
	double NextRepeat = 0.0; // real time of the next step while left / right is held
};
