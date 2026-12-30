#include "BBCourt.h"

#include "BBGym.h"
#include "BBUtils.h"
#include "Components/StaticMeshComponent.h"

namespace
{
	constexpr float LineW = 5.f;
	constexpr float Baseline = -157.5f;  // rim center is 1.575 m from the baseline
	constexpr float HalfWidth = 750.f;
	constexpr float HalfCourtX = Baseline + 1400.f;
}

ABBCourt::ABBCourt()
{
	PrimaryActorTick.bCanEverTick = false;
	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);
}

void ABBCourt::BeginPlay()
{
	Super::BeginPlay();

	if (BBGym::IsAvailable())
	{
		BBGym::Build(this, Root);
		LineColor = FLinearColor(0.012f, 0.012f, 0.013f); // black lines on the parquet, as in the scene
	}
	else
	{
		// Floor (top surface at Z = 0) with a margin around the court
		BB::AddMesh(this, Root, BB::Cube(), FVector(450.f, 0, -10.f), FRotator::ZeroRotator,
			FVector(3200.f, 2200.f, 20.f), FLinearColor(0.72f, 0.45f, 0.22f), true);

		// Painted key
		BB::AddMesh(this, Root, BB::Cube(), FVector(Baseline + 290.f, 0, 0.1f), FRotator::ZeroRotator,
			FVector(580.f, 490.f, 0.2f), FLinearColor(0.55f, 0.12f, 0.08f), false);
	}

	// Boundary + half court line
	AddLine({ Baseline, -HalfWidth }, { Baseline, HalfWidth });
	AddLine({ Baseline, -HalfWidth }, { HalfCourtX, -HalfWidth });
	AddLine({ Baseline, HalfWidth }, { HalfCourtX, HalfWidth });
	AddLine({ HalfCourtX, -HalfWidth }, { HalfCourtX, HalfWidth });

	// Key and free-throw line (5.8 m from baseline)
	const float FTX = Baseline + 580.f;
	AddLine({ Baseline, -245.f }, { FTX, -245.f });
	AddLine({ Baseline, 245.f }, { FTX, 245.f });
	AddLine({ FTX, -245.f }, { FTX, 245.f });
	AddArc({ FTX, 0 }, 180.f, -90.f, 90.f, 24);

	// Three-point line: 6.75 m arc, straight parts at 6.6 m from the center line
	const float ArcR = 675.f, SideY = 660.f;
	const float ArcDeg = FMath::RadiansToDegrees(FMath::Asin(SideY / ArcR));
	const float SideEndX = ArcR * FMath::Cos(FMath::DegreesToRadians(ArcDeg));
	AddLine({ Baseline, -SideY }, { SideEndX, -SideY });
	AddLine({ Baseline, SideY }, { SideEndX, SideY });
	AddArc({ 0, 0 }, ArcR, -ArcDeg, ArcDeg, 48);

	// Center circle
	AddArc({ HalfCourtX, 0 }, 180.f, 90.f, 270.f, 24);
}

void ABBCourt::AddLine(const FVector2D& A, const FVector2D& B)
{
	const FVector2D D = B - A;
	const float Len = D.Size() + LineW;
	const float Yaw = FMath::RadiansToDegrees(FMath::Atan2(D.Y, D.X));
	const FVector2D Mid = (A + B) * 0.5f;
	UStaticMeshComponent* C = BB::AddMesh(this, Root, BB::Cube(), FVector(Mid.X, Mid.Y, 0.25f), FRotator(0, Yaw, 0),
		FVector(Len, LineW, 0.5f), LineColor, false);
	C->SetCastShadow(false);
}

void ABBCourt::AddArc(const FVector2D& Center, float Radius, float FromDeg, float ToDeg, int32 Segments)
{
	for (int32 i = 0; i < Segments; ++i)
	{
		const float A0 = FMath::DegreesToRadians(FMath::Lerp(FromDeg, ToDeg, float(i) / Segments));
		const float A1 = FMath::DegreesToRadians(FMath::Lerp(FromDeg, ToDeg, float(i + 1) / Segments));
		AddLine(Center + FVector2D(FMath::Cos(A0), FMath::Sin(A0)) * Radius,
			Center + FVector2D(FMath::Cos(A1), FMath::Sin(A1)) * Radius);
	}
}
