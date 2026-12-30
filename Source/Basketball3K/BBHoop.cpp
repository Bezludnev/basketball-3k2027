#include "BBHoop.h"

#include "BBUtils.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"

namespace
{
	// Backboard collider, the same with every visual
	const float BoardFrontX = -(ABBHoop::GetRimRingRadius() + BBHoopDims::RimTubeRadius + BBHoopDims::RimToBoard);
	constexpr float BoardT = 5.f, BoardBottom = 290.f, BoardW = 183.f, BoardH = 107.f;
}

ABBHoop::ABBHoop()
{
	PrimaryActorTick.bCanEverTick = false;
	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);
}

FVector ABBHoop::GetRimCenter() const
{
	return GetActorTransform().TransformPosition(FVector(0.f, 0.f, BBHoopDims::RimHeight));
}

void ABBHoop::BeginPlay()
{
	Super::BeginPlay();

	BuildRimColliders();
	if (UStaticMesh* GymHoop = BB::LoadOptionalMesh(TEXT("/Game/Gym/SM_Gym_Hoop.SM_Gym_Hoop")))
	{
		BuildGymHoop(GymHoop);
		return;
	}

	const FLinearColor White(0.92f, 0.92f, 0.95f);
	const FLinearColor Red(0.8f, 0.08f, 0.04f);
	const FLinearColor Steel(0.18f, 0.2f, 0.24f);
	const FLinearColor Orange(1.f, 0.3f, 0.03f);

	const float R = GetRimRingRadius();
	const float BoardCX = BoardFrontX - BoardT * 0.5f;

	// Backboard
	BB::AddMesh(this, Root, BB::Cube(), FVector(BoardCX, 0, BoardBottom + BoardH * 0.5f), FRotator::ZeroRotator,
		FVector(BoardT, BoardW, BoardH), White, true);

	// Lines on the board front: border + shooter square (59x45, bottom edge at rim height)
	const float LX = BoardFrontX + 0.6f, T = 5.f;
	auto Line = [&](float Y, float Z, float W, float H)
	{
		BB::AddMesh(this, Root, BB::Cube(), FVector(LX, Y, Z), FRotator::ZeroRotator, FVector(1.f, W, H), Red, false);
	};
	Line(0, BoardBottom + BoardH - T * 0.5f, BoardW, T);
	Line(0, BoardBottom + T * 0.5f, BoardW, T);
	Line(-(BoardW - T) * 0.5f, BoardBottom + BoardH * 0.5f, T, BoardH);
	Line((BoardW - T) * 0.5f, BoardBottom + BoardH * 0.5f, T, BoardH);
	Line(0, BBHoopDims::RimHeight + 45.f - T * 0.5f, 59.f, T);
	Line(0, BBHoopDims::RimHeight + T * 0.5f, 59.f, T);
	Line(-(59.f - T) * 0.5f, BBHoopDims::RimHeight + 22.5f, T, 45.f);
	Line((59.f - T) * 0.5f, BBHoopDims::RimHeight + 22.5f, T, 45.f);

	// Bracket between board and rim
	BB::AddMesh(this, Root, BB::Cube(), FVector((BoardFrontX - R) * 0.5f, 0, BBHoopDims::RimHeight - 2.f), FRotator::ZeroRotator,
		FVector(FMath::Abs(BoardFrontX + R), 12.f, 3.f), Orange, false);

	// Pole, arm and base
	const float PoleX = -150.f;
	BB::AddMesh(this, Root, BB::Cylinder(), FVector(PoleX, 0, 175.f), FRotator::ZeroRotator, FVector(20, 20, 350), Steel, true);
	const float ArmEnd = BoardCX - BoardT * 0.5f;
	BB::AddMesh(this, Root, BB::Cube(), FVector((PoleX + ArmEnd) * 0.5f, 0, 330.f), FRotator::ZeroRotator,
		FVector(FMath::Abs(ArmEnd - PoleX), 14, 14), Steel, true);
	BB::AddMesh(this, Root, BB::Cube(), FVector(PoleX - 20.f, 0, 30.f), FRotator::ZeroRotator, FVector(120, 100, 60), Steel, true);

	// Rim + net visual: Blender model if imported, otherwise primitives
	if (UStaticMesh* RimMesh = BB::LoadOptionalMesh(TEXT("/Game/Models/SM_RimNet.SM_RimNet")))
	{
		UStaticMeshComponent* C = BB::AddMeshRaw(this, Root, RimMesh, FVector(0, 0, BBHoopDims::RimHeight), FRotator::ZeroRotator,
			FVector(1.f), false);
		const FBoxSphereBounds B = RimMesh->GetBounds();
		const float Ext = FMath::Max(B.BoxExtent.X, B.BoxExtent.Y);
		if (Ext > KINDA_SMALL_NUMBER)
		{
			C->SetRelativeScale3D(FVector((R + BBHoopDims::RimTubeRadius) / Ext)); // fit regardless of export units
		}
	}
	else
	{
		BuildFallbackRimAndNet();
	}
}

void ABBHoop::BuildRimColliders()
{
	// Ring of small spheres (works with any visual)
	const float R = GetRimRingRadius();
	for (int32 i = 0; i < BBHoopDims::RimColliderCount; ++i)
	{
		const float A = 2.f * UE_PI * i / BBHoopDims::RimColliderCount;
		USphereComponent* S = NewObject<USphereComponent>(this);
		S->InitSphereRadius(BBHoopDims::RimTubeRadius + 0.3f);
		S->SetCollisionProfileName(TEXT("BlockAll"));
		S->SetupAttachment(Root);
		S->SetRelativeLocation(FVector(R * FMath::Cos(A), R * FMath::Sin(A), BBHoopDims::RimHeight));
		S->RegisterComponent();
		AddInstanceComponent(S);
	}
}

void ABBHoop::BuildGymHoop(UStaticMesh* Mesh)
{
	// The export already fits the visual to the rim and board colliders
	BB::AddMeshRaw(this, Root, Mesh, FVector::ZeroVector, FRotator::ZeroRotator, FVector(1.f), false);
	BB::AddCollider(this, Root, FVector(BoardFrontX - BoardT * 0.5f, 0.f, BoardBottom + BoardH * 0.5f), FVector(BoardT, BoardW, BoardH));

	// Rolling base with the padding, and the bent arm
	BB::AddCollider(this, Root, FVector(-295.f, 0.f, 62.f), FVector(196.f, 124.f, 125.f));
	const FVector Arm[] = { FVector(-312.f, 0.f, 70.f), FVector(-277.f, 0.f, 190.f), FVector(-192.f, 0.f, 300.f), FVector(-54.f, 0.f, 338.f) };
	for (int32 i = 0; i + 1 < UE_ARRAY_COUNT(Arm); ++i)
	{
		UStaticMeshComponent* C = BB::AddMeshRaw(this, Root, BB::Cylinder(), FVector::ZeroVector, FRotator::ZeroRotator, FVector(1.f), true);
		C->SetVisibility(false);
		BB::PlaceSegment(C, GetActorTransform().TransformPosition(Arm[i]), GetActorTransform().TransformPosition(Arm[i + 1]), 10.f, 10.f,
			GetActorUpVector());
	}
}

void ABBHoop::BuildFallbackRimAndNet()
{
	const FLinearColor Orange(1.f, 0.3f, 0.03f);
	const FLinearColor NetColor(0.95f, 0.95f, 0.95f);
	const FTransform& X = GetActorTransform();
	const float R = GetRimRingRadius();
	const int32 N = 32;

	auto Ring = [&](float Radius, float Z, int32 Count, int32 Idx) { const float A = 2.f * UE_PI * Idx / Count; return FVector(Radius * FMath::Cos(A), Radius * FMath::Sin(A), Z); };
	auto Segment = [&](const FVector& LA, const FVector& LB, float Rad, const FLinearColor& Col)
	{
		UStaticMeshComponent* C = BB::AddMesh(this, Root, BB::Cylinder(), FVector::ZeroVector, FRotator::ZeroRotator, FVector(1.f), Col, false);
		C->SetCastShadow(false);
		BB::PlaceSegment(C, X.TransformPosition(LA), X.TransformPosition(LB), Rad, Rad, X.GetUnitAxis(EAxis::Z));
	};

	for (int32 i = 0; i < N; ++i)
	{
		Segment(Ring(R, BBHoopDims::RimHeight, N, i), Ring(R, BBHoopDims::RimHeight, N, i + 1), BBHoopDims::RimTubeRadius, Orange);
	}

	// Simple diamond net: 12 strands twisting both ways + bottom ring
	const int32 Strands = 12;
	const float NetDepth = 40.f, BottomR = 15.f;
	for (int32 i = 0; i < Strands; ++i)
	{
		const FVector Top = Ring(R - 0.5f, BBHoopDims::RimHeight, Strands, i);
		Segment(Top, Ring(BottomR, BBHoopDims::RimHeight - NetDepth, Strands * 2, i * 2 + 1), 0.35f, NetColor);
		Segment(Top, Ring(BottomR, BBHoopDims::RimHeight - NetDepth, Strands * 2, i * 2 - 1), 0.35f, NetColor);
	}
	for (int32 i = 0; i < Strands * 2; ++i)
	{
		Segment(Ring(BottomR, BBHoopDims::RimHeight - NetDepth, Strands * 2, i), Ring(BottomR, BBHoopDims::RimHeight - NetDepth, Strands * 2, i + 1), 0.35f, NetColor);
	}
}
