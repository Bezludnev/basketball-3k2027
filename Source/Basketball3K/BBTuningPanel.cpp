#include "BBTuningPanel.h"

#include "BBShooter.h"
#include "BBZombie.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "InputCoreTypes.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSlider.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	constexpr float PanelWidth = 470.f, PanelHeight = 620.f;
	constexpr double RepeatDelay = 0.35, RepeatInterval = 0.05; // held left / right, real seconds

	const FLinearColor Accent(1.f, 0.75f, 0.2f);

	FString SettingsFile() { return FPaths::ProjectSavedDir() / TEXT("Tuning.txt"); }

	FSlateFontInfo Font(const TCHAR* Face, int32 Size) { return FCoreStyle::GetDefaultFontStyle(Face, Size); }
}

float FBBTunable::Get() const
{
	const UObject* O = Object.Get();
	if (!O)
	{
		return Default;
	}
	if (const FFloatProperty* F = CastField<FFloatProperty>(Property))
	{
		return F->GetPropertyValue_InContainer(O);
	}
	return float(CastFieldChecked<FIntProperty>(Property)->GetPropertyValue_InContainer(O));
}

void FBBTunable::Set(float Value)
{
	UObject* O = Object.Get();
	if (!O)
	{
		return;
	}
	Value = FMath::Clamp(FMath::GridSnap(Value, Step), Min, Max);
	if (const FFloatProperty* F = CastField<FFloatProperty>(Property))
	{
		F->SetPropertyValue_InContainer(O, Value);
	}
	else
	{
		CastFieldChecked<FIntProperty>(Property)->SetPropertyValue_InContainer(O, FMath::RoundToInt32(Value));
	}
}

FString FBBTunable::Key() const
{
	return Property->GetOwnerStruct()->GetName() + TEXT(".") + Property->GetName();
}

UBBTuningPanel::UBBTuningPanel()
{
	PrimaryComponentTick.bCanEverTick = true;
}

APlayerController* UBBTuningPanel::GetPC() const
{
	return GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
}

bool UBBTuningPanel::Bind()
{
	const APlayerController* PC = GetPC();
	ABBShooter* Player = PC ? Cast<ABBShooter>(PC->GetPawn()) : nullptr;
	ABBZombie* Zombie = Player ? Player->GetZombie() : nullptr;
	if (!Zombie)
	{
		return false; // not spawned yet
	}

	const TCHAR* Section = TEXT("CAMERA");
	Add(Section, Player, TEXT("CameraDistance"), TEXT("Distance, cm"), 150.f, 1200.f, 10.f);
	Add(Section, Player, TEXT("CameraHeight"), TEXT("Height, cm"), 30.f, 700.f, 10.f);
	Add(Section, Player, TEXT("CameraSide"), TEXT("Side shift, cm"), -500.f, 500.f, 10.f);
	Add(Section, Player, TEXT("CameraOrbit"), TEXT("Around the player, deg"), -180.f, 180.f, 5.f);
	Add(Section, Player, TEXT("CameraLookHeight"), TEXT("Look at height, cm"), 0.f, 350.f, 5.f);
	Add(Section, Player, TEXT("CameraLookAhead"), TEXT("Look towards the rim"), 0.f, 1.f, 0.05f);
	Add(Section, Player, TEXT("CameraFov"), TEXT("Field of view, deg"), 30.f, 110.f, 1.f);

	Section = TEXT("GAME");
	Add(Section, GetWorld()->GetWorldSettings(), TEXT("TimeDilation"), TEXT("Game speed (slow motion)"), 0.1f, 1.5f, 0.05f, false);
	Add(Section, Player, TEXT("ShotClockTime"), TEXT("Shot clock, s *"), 5.f, 60.f, 1.f);
	Add(Section, Player, TEXT("BitesPerPossession"), TEXT("Bites *"), 0.f, 10.f, 1.f);
	Add(Section, Player, TEXT("BiteStunTime"), TEXT("Bite stun, s"), 0.5f, 8.f, 0.1f);
	Add(Section, Player, TEXT("MaxAttempts"), TEXT("Possessions in a game"), 1.f, 20.f, 1.f);
	Add(Section, Player, TEXT("ShotDistance"), TEXT("Start distance, cm *"), 200.f, 1100.f, 10.f);

	Section = TEXT("PLAYER");
	Add(Section, Player, TEXT("MoveSpeed"), TEXT("Speed, cm/s"), 80.f, 500.f, 5.f);
	Add(Section, Player, TEXT("BurstScale"), TEXT("Burst after a move, x"), 1.f, 3.f, 0.05f);
	Add(Section, Player, TEXT("BurstTime"), TEXT("Burst length, s"), 0.f, 2.f, 0.05f);
	Add(Section, Player, TEXT("Slouch"), TEXT("Zombie slouch"), 0.f, 3.f, 0.05f);

	Section = TEXT("SHOT");
	Add(Section, Player, TEXT("MeterSpeed"), TEXT("Meter speed"), 0.3f, 3.f, 0.05f);
	Add(Section, Player, TEXT("GreenHalfWidth"), TEXT("Green zone"), 0.01f, 0.2f, 0.005f);
	Add(Section, Player, TEXT("ContestPenalty"), TEXT("Penalty when covered"), 0.f, 6.f, 0.1f);
	Add(Section, Player, TEXT("LaunchAngleDeg"), TEXT("Arc, deg"), 40.f, 75.f, 1.f);

	Section = TEXT("ZOMBIE");
	Add(Section, Zombie, TEXT("MoveSpeed"), TEXT("Speed, cm/s"), 50.f, 500.f, 5.f);
	Add(Section, Zombie, TEXT("Awareness"), TEXT("Reaction"), 0.5f, 15.f, 0.5f);
	Add(Section, Zombie, TEXT("GuardGap"), TEXT("Distance it keeps, cm"), 70.f, 400.f, 5.f);
	Add(Section, Zombie, TEXT("StealReach"), TEXT("Steal reach, cm"), 0.f, 250.f, 5.f);
	Add(Section, Zombie, TEXT("SwingWindUp"), TEXT("Steal warning, s"), 0.1f, 1.5f, 0.05f);
	Add(Section, Zombie, TEXT("BiteRange"), TEXT("Can be bitten from, cm"), 80.f, 400.f, 5.f);

	Load();
	return true;
}

void UBBTuningPanel::Add(const TCHAR* Section, UObject* Object, FName Property, const TCHAR* Label, float Min, float Max, float Step, bool bSaved)
{
	FProperty* P = FindFProperty<FProperty>(Object->GetClass(), Property);
	if (!P || !(P->IsA<FFloatProperty>() || P->IsA<FIntProperty>()))
	{
		UE_LOG(LogTemp, Warning, TEXT("[Basketball3K] Tuning: no float or int32 property %s in %s"), *Property.ToString(), *Object->GetClass()->GetName());
		return;
	}
	FBBTunable T;
	T.Section = Section;
	T.Label = Label;
	T.Object = Object;
	T.Property = P;
	T.Min = Min;
	T.Max = Max;
	T.Step = Step;
	T.bSaved = bSaved;
	T.Default = T.Get();
	Tunables.Add(T);
}

void UBBTuningPanel::Load()
{
	TArray<FString> Lines;
	if (!FFileHelper::LoadFileToStringArray(Lines, *SettingsFile()))
	{
		return;
	}
	bool bAny = false;
	for (const FString& Line : Lines)
	{
		FString Key, Value;
		if (!Line.Split(TEXT("="), &Key, &Value))
		{
			continue;
		}
		for (FBBTunable& T : Tunables)
		{
			if (T.bSaved && T.Key() == Key && Value.IsNumeric())
			{
				T.Set(FCString::Atof(*Value));
				bAny = true;
			}
		}
	}
	ABBShooter* Player = GetPC() ? Cast<ABBShooter>(GetPC()->GetPawn()) : nullptr;
	if (bAny && Player)
	{
		UE_LOG(LogTemp, Log, TEXT("[Basketball3K] Tuning loaded from %s"), *SettingsFile());
		Player->ResetGame(); // the first possession started with the values from the code
	}
}

void UBBTuningPanel::Save() const
{
	if (Tunables.Num() == 0)
	{
		return;
	}
	TArray<FString> Lines;
	for (const FBBTunable& T : Tunables)
	{
		if (T.bSaved && T.Object.IsValid() && !FMath::IsNearlyEqual(T.Get(), T.Default, T.Step * 0.1f))
		{
			Lines.Add(T.Key() + TEXT("=") + FString::SanitizeFloat(T.Get()));
		}
	}
	FFileHelper::SaveStringArrayToFile(Lines, *SettingsFile());
}

void UBBTuningPanel::EndPlay(const EEndPlayReason::Type Reason)
{
	if (Panel)
	{
		Close();
	}
	Super::EndPlay(Reason);
}

void UBBTuningPanel::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	APlayerController* PC = GetPC();
	if (!PC || (Tunables.Num() == 0 && !Bind()))
	{
		return;
	}
	if (PC->WasInputKeyJustPressed(EKeys::Tab) || PC->WasInputKeyJustPressed(EKeys::Gamepad_Special_Left))
	{
		if (Panel)
		{
			Close();
		}
		else
		{
			Open();
		}
	}
	if (Panel)
	{
		HandleKeys(PC);
	}
}

void UBBTuningPanel::HandleKeys(APlayerController* PC)
{
	auto Pressed = [PC](const FKey& A, const FKey& B) { return PC->WasInputKeyJustPressed(A) || PC->WasInputKeyJustPressed(B); };
	auto Down = [PC](const FKey& A, const FKey& B) { return PC->IsInputKeyDown(A) || PC->IsInputKeyDown(B); };

	const int32 Move = (Pressed(EKeys::Down, EKeys::Gamepad_DPad_Down) ? 1 : 0) - (Pressed(EKeys::Up, EKeys::Gamepad_DPad_Up) ? 1 : 0);
	if (Move != 0)
	{
		Selected = (Selected + Move + Tunables.Num()) % Tunables.Num();
		Scroll->ScrollDescendantIntoView(Rows[Selected]);
	}

	// Real time: the sliders must not slow down with the game speed
	const double Now = FPlatformTime::Seconds();
	const bool bTap = Pressed(EKeys::Left, EKeys::Gamepad_DPad_Left) || Pressed(EKeys::Right, EKeys::Gamepad_DPad_Right);
	const int32 Dir = (Down(EKeys::Right, EKeys::Gamepad_DPad_Right) ? 1 : 0) - (Down(EKeys::Left, EKeys::Gamepad_DPad_Left) ? 1 : 0);
	if (Dir != 0 && (bTap || Now >= NextRepeat))
	{
		FBBTunable& T = Tunables[Selected];
		T.Set(T.Get() + Dir * T.Step);
		NextRepeat = Now + (bTap ? RepeatDelay : RepeatInterval);
	}
}

void UBBTuningPanel::Open()
{
	APlayerController* PC = GetPC();
	UGameViewportClient* Viewport = GetWorld()->GetGameViewport();
	if (!PC || !Viewport)
	{
		return;
	}
	Panel = BuildPanel();
	Viewport->AddViewportWidgetContent(Panel.ToSharedRef(), 10);
	Scroll->ScrollDescendantIntoView(Rows[Selected]);

	// The mouse works on the sliders, the keyboard and the gamepad keep playing
	FInputModeGameAndUI Mode;
	Mode.SetHideCursorDuringCapture(false);
	PC->SetInputMode(Mode);
	PC->SetShowMouseCursor(true);
}

void UBBTuningPanel::Close()
{
	Save();
	if (UGameViewportClient* Viewport = GetWorld() ? GetWorld()->GetGameViewport() : nullptr)
	{
		Viewport->RemoveViewportWidgetContent(Panel.ToSharedRef());
	}
	Panel.Reset();
	Scroll.Reset();
	Rows.Reset();
	if (APlayerController* PC = GetPC())
	{
		PC->SetInputMode(FInputModeGameOnly());
		PC->SetShowMouseCursor(false);
	}
}

TSharedRef<SWidget> UBBTuningPanel::BuildPanel()
{
	Rows.Reset();
	SAssignNew(Scroll, SScrollBox);
	const TCHAR* Section = nullptr;
	for (int32 i = 0; i < Tunables.Num(); ++i)
	{
		if (Tunables[i].Section != Section)
		{
			Section = Tunables[i].Section;
			Scroll->AddSlot().Padding(4.f, 10.f, 4.f, 2.f)
			[
				SNew(STextBlock).Text(FText::FromString(Section)).Font(Font(TEXT("Bold"), 11)).ColorAndOpacity(Accent)
			];
		}
		const TSharedRef<SWidget> Row = BuildRow(i);
		Rows.Add(Row);
		Scroll->AddSlot()[Row];
	}

	const FString Help = TEXT("Tab / View - close.  Mouse, arrows or D-pad.  * - from the next possession");
	auto Button = [](const TCHAR* Text)
	{
		return SNew(STextBlock).Text(FText::FromString(Text)).Font(Font(TEXT("Regular"), 10));
	};
	return SNew(SBox)
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Center)
		.Padding(FMargin(0.f, 0.f, 16.f, 0.f))
		[
			SNew(SBorder)
			.BorderImage(FCoreStyle::Get().GetBrush("GenericWhiteBox"))
			.BorderBackgroundColor(FLinearColor(0.01f, 0.01f, 0.015f, 0.82f))
			.Padding(12.f)
			[
				SNew(SBox)
				.WidthOverride(PanelWidth)
				.MaxDesiredHeight(PanelHeight)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(STextBlock).Text(FText::FromString(TEXT("SETTINGS"))).Font(Font(TEXT("Bold"), 15))
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)
					[
						SNew(STextBlock).Text(FText::FromString(Help)).Font(Font(TEXT("Regular"), 9)).ColorAndOpacity(FLinearColor(0.6f, 0.6f, 0.6f))
					]
					+ SVerticalBox::Slot().FillHeight(1.f)
					[
						Scroll.ToSharedRef()
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 8.f, 0.f, 0.f)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth()
						[
							SNew(SButton).IsFocusable(false).OnClicked_UObject(this, &UBBTuningPanel::OnResetAll)[Button(TEXT("Reset all"))]
						]
						+ SHorizontalBox::Slot().AutoWidth().Padding(8.f, 0.f)
						[
							SNew(SButton).IsFocusable(false).OnClicked_UObject(this, &UBBTuningPanel::OnRestart)[Button(TEXT("Restart the game"))]
						]
					]
				]
			]
		];
}

TSharedRef<SWidget> UBBTuningPanel::BuildRow(int32 Index)
{
	const FBBTunable& T = Tunables[Index];
	return SNew(SBorder)
		.BorderImage(FCoreStyle::Get().GetBrush("GenericWhiteBox"))
		.BorderBackgroundColor_UObject(this, &UBBTuningPanel::GetRowColor, Index)
		.Padding(FMargin(6.f, 2.f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(0.45f).VAlign(VAlign_Center)
			[
				SNew(STextBlock).Text(FText::FromString(T.Label)).Font(Font(TEXT("Regular"), 10))
			]
			+ SHorizontalBox::Slot().FillWidth(0.4f).VAlign(VAlign_Center)
			[
				SNew(SSlider)
				.IsFocusable(false)
				.MinValue(T.Min)
				.MaxValue(T.Max)
				.Value_UObject(this, &UBBTuningPanel::GetValue, Index)
				.OnValueChanged_UObject(this, &UBBTuningPanel::SetValue, Index)
			]
			+ SHorizontalBox::Slot().FillWidth(0.15f).VAlign(VAlign_Center).HAlign(HAlign_Right).Padding(6.f, 0.f)
			[
				SNew(STextBlock).Text_UObject(this, &UBBTuningPanel::GetValueText, Index).Font(Font(TEXT("Bold"), 10))
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SButton).IsFocusable(false).OnClicked_UObject(this, &UBBTuningPanel::OnResetOne, Index)
				[
					SNew(STextBlock).Text(FText::FromString(TEXT("reset"))).Font(Font(TEXT("Regular"), 8))
				]
			]
		];
}

float UBBTuningPanel::GetValue(int32 Index) const
{
	return Tunables[Index].Get();
}

void UBBTuningPanel::SetValue(float Value, int32 Index)
{
	Selected = Index;
	Tunables[Index].Set(Value);
}

FText UBBTuningPanel::GetValueText(int32 Index) const
{
	const FBBTunable& T = Tunables[Index];
	const int32 Digits = T.Step >= 1.f ? 0 : (T.Step >= 0.1f ? 1 : (T.Step >= 0.01f ? 2 : 3));
	return FText::FromString(FString::Printf(TEXT("%.*f"), Digits, T.Get()));
}

FSlateColor UBBTuningPanel::GetRowColor(int32 Index) const
{
	return FLinearColor(1.f, 1.f, 1.f, Index == Selected ? 0.16f : 0.f);
}

FReply UBBTuningPanel::OnResetOne(int32 Index)
{
	Selected = Index;
	Tunables[Index].Set(Tunables[Index].Default);
	return FReply::Handled();
}

FReply UBBTuningPanel::OnResetAll()
{
	for (FBBTunable& T : Tunables)
	{
		T.Set(T.Default);
	}
	return FReply::Handled();
}

FReply UBBTuningPanel::OnRestart()
{
	if (ABBShooter* Player = GetPC() ? Cast<ABBShooter>(GetPC()->GetPawn()) : nullptr)
	{
		Player->ResetGame();
	}
	return FReply::Handled();
}
