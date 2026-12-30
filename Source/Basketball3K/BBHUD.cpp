#include "BBHUD.h"

#include "BBShooter.h"
#include "BBTuningPanel.h"
#include "BBZombie.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"

ABBHUD::ABBHUD()
{
	Tuning = CreateDefaultSubobject<UBBTuningPanel>(TEXT("Tuning"));
}

void ABBHUD::DrawCentered(const FString& Text, float CenterX, float Y, const FLinearColor& Color, UFont* Font, float Scale)
{
	float W = 0.f, H = 0.f;
	GetTextSize(Text, W, H, Font, Scale);
	DrawText(Text, Color, CenterX - W * 0.5f, Y, Font, Scale);
}

void ABBHUD::DrawBacking(const FString& Text, float CenterX, float Y, UFont* Font, float Scale)
{
	float W = 0.f, H = 0.f;
	GetTextSize(Text, W, H, Font, Scale);
	const float Pad = 0.35f * H;
	DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.55f), CenterX - W * 0.5f - 2.f * Pad, Y - Pad * 0.5f, W + 4.f * Pad, H + Pad);
}

void ABBHUD::DrawHUD()
{
	Super::DrawHUD();

	const ABBShooter* S = Cast<ABBShooter>(GetOwningPawn());
	if (!Canvas || !S || !GEngine)
	{
		return;
	}

	UFont* Big = GEngine->GetLargeFont();
	UFont* Small = GEngine->GetSmallFont();
	const float SW = Canvas->SizeX, SH = Canvas->SizeY;
	const float U = SH / 1080.f;
	const EBBShotState State = S->GetState();

	// --- Score panel ---
	const int32 Max = S->GetMaxAttempts();
	const bool bShotActive = State == EBBShotState::Ready || State == EBBShotState::Shooting || State == EBBShotState::InFlight;
	const int32 Current = FMath::Min(S->GetAttempts() + (bShotActive ? 1 : 0), Max);

	DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.55f), 24 * U, 24 * U, 360 * U, 200 * U);
	DrawText(FString::Printf(TEXT("POSSESSION %d / %d"), Current, Max), FLinearColor::White, 44 * U, 36 * U, Big, 1.4f * U);
	DrawText(FString::Printf(TEXT("POINTS: %d"), S->GetScore()), FLinearColor(1.f, 0.75f, 0.2f), 44 * U, 76 * U, Big, 1.4f * U);

	const TArray<bool>& History = S->GetHistory();
	for (int32 i = 0; i < Max; ++i)
	{
		FLinearColor C(0.35f, 0.35f, 0.35f);
		if (i < History.Num())
		{
			C = History[i] ? FLinearColor(0.2f, 0.9f, 0.3f) : FLinearColor(0.9f, 0.2f, 0.2f);
		}
		DrawRect(C, (44 + i * 34) * U, 128 * U, 24 * U, 24 * U);
	}

	// --- Bites and the shot clock ---
	DrawText(TEXT("BITES"), FLinearColor::White, 44 * U, 172 * U, Big, 1.2f * U);
	for (int32 i = 0; i < S->GetMaxBites(); ++i)
	{
		DrawRect(i < S->GetBitesLeft() ? FLinearColor(0.85f, 0.05f, 0.05f) : FLinearColor(0.3f, 0.3f, 0.3f), (150 + i * 40) * U, 176 * U, 30 * U, 24 * U);
	}
	const float Clock = S->GetShotClock();
	DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.55f), SW * 0.5f - 80 * U, 24 * U, 160 * U, 90 * U);
	DrawCentered(Clock < 5.f ? FString::Printf(TEXT("%.1f"), Clock) : FString::Printf(TEXT("%d"), FMath::CeilToInt(Clock)), SW * 0.5f, 36 * U,
		Clock < 5.f ? FLinearColor(1.f, 0.2f, 0.15f) : FLinearColor(1.f, 0.75f, 0.2f), Big, 3.f * U);

	// --- Over the zombie: its swing is coming / close enough to bite ---
	if (const ABBZombie* Z = S->GetZombie(); Z && State == EBBShotState::Ready)
	{
		const FVector P = Project(Z->GetActorLocation() + FVector(0.f, 0.f, 215.f));
		if (P.Z > 0.f)
		{
			if (Z->IsWindingUp())
			{
				DrawCentered(TEXT("!"), P.X, P.Y - 50 * U, FLinearColor(1.f, 0.15f, 0.1f), Big, 4.f * U);
			}
			else if (S->CanBite())
			{
				DrawCentered(S->IsGamepadActive() ? TEXT("B - BITE") : TEXT("F - BITE"), P.X, P.Y, FLinearColor(1.f, 0.85f, 0.3f), Big, 1.2f * U);
			}
		}
	}

	DrawText(FString::Printf(TEXT("Distance: %.1f m"), S->GetShotDistance() / 100.f), FLinearColor(0.85f, 0.85f, 0.85f),
		SW - 260 * U, 36 * U, Big, 1.2f * U);

	// --- Power meter ---
	if (State != EBBShotState::GameOver)
	{
		const float BW = 640 * U, BH = 30 * U;
		const float X0 = SW * 0.5f - BW * 0.5f, Y0 = SH - 130 * U;
		const float Sweet = S->GetSweetSpot();
		const float Yel = S->GetYellowHalfWidth(), Grn = S->GetGreenHalfWidth();

		DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.6f), X0 - 5 * U, Y0 - 5 * U, BW + 10 * U, BH + 10 * U);
		DrawRect(FLinearColor(0.22f, 0.22f, 0.25f), X0, Y0, BW, BH);
		DrawRect(FLinearColor(0.95f, 0.8f, 0.15f), X0 + BW * (Sweet - Yel), Y0, BW * 2.f * Yel, BH);
		DrawRect(FLinearColor(0.15f, 0.85f, 0.3f), X0 + BW * (Sweet - Grn), Y0, BW * 2.f * Grn, BH);

		const float MX = X0 + BW * FMath::Clamp(S->GetMeter(), 0.f, 1.f);
		DrawRect(FLinearColor::White, MX - 3 * U, Y0 - 12 * U, 6 * U, BH + 24 * U);

		const bool bCovered = State == EBBShotState::Ready && S->GetContest() > 0.3f;
		const FString Hint = bCovered ? FString(TEXT("COVERED! Shake the zombie off or bite it")) : State == EBBShotState::Ready
			? (S->IsGamepadActive() ? TEXT("Press X when the marker is in the GREEN zone") : TEXT("Press SPACE when the marker is in the GREEN zone"))
			: TEXT(" ");
		if (State == EBBShotState::Ready)
		{
			DrawBacking(Hint, SW * 0.5f, Y0 - 50 * U, Big, 1.1f * U); // the court is almost white
		}
		DrawCentered(Hint, SW * 0.5f, Y0 - 50 * U, bCovered ? FLinearColor(1.f, 0.45f, 0.3f) : FLinearColor::White, Big, 1.1f * U);
	}

	// --- Result message ---
	const float Age = S->GetMessageAge();
	if (!S->GetMessage().IsEmpty() && Age < 1.6f && State != EBBShotState::GameOver)
	{
		FLinearColor C = S->IsMessageGood() ? FLinearColor(0.25f, 1.f, 0.35f) : FLinearColor(1.f, 0.3f, 0.25f);
		C.A = FMath::Clamp(1.6f - Age, 0.f, 1.f);
		DrawCentered(S->GetMessage(), SW * 0.5f, SH * 0.28f, C, Big, (3.5f + Age * 0.8f) * U);
	}

	if (State == EBBShotState::GameOver)
	{
		DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.6f), SW * 0.5f - 420 * U, SH * 0.3f, 840 * U, 220 * U);
		DrawCentered(FString::Printf(TEXT("%d POINTS  (%d / %d)"), S->GetScore(), S->GetMade(), Max), SW * 0.5f, SH * 0.3f + 30 * U,
			FLinearColor(1.f, 0.75f, 0.2f), Big, 3.f * U);
		DrawCentered(S->IsGamepadActive() ? TEXT("Press Menu to play again") : TEXT("Press R to play again"), SW * 0.5f, SH * 0.3f + 140 * U, FLinearColor::White, Big, 1.4f * U);
	}

	// --- Controls ---
	const TCHAR* Controls = S->IsGamepadActive()
		? TEXT("Left stick - move    Right stick: side - crossover, up - between legs, down - behind back    B - bite    X - shoot    Menu - restart    View - settings")
		: TEXT("WASD - move    Q - crossover    E - between legs    C - behind back    F - bite    SPACE - shoot    R - restart    Tab - settings    (Xbox gamepad supported)");
	DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.55f), 0.f, SH - 52 * U, SW, 52 * U);
	DrawText(Controls, FLinearColor(0.9f, 0.9f, 0.9f, 0.8f), 24 * U, SH - 44 * U, Small, 1.5f * U);
}
