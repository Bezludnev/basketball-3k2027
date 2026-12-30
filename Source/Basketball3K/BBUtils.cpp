#include "BBUtils.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

namespace BB
{
	UStaticMesh* Cube() { return LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")); }
	UStaticMesh* Cylinder() { return LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder")); }
	UStaticMesh* Sphere() { return LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere")); }

	UStaticMesh* LoadOptionalMesh(const TCHAR* ObjectPath)
	{
		return LoadObject<UStaticMesh>(nullptr, ObjectPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
	}

	void Paint(UPrimitiveComponent* Comp, const FLinearColor& Color)
	{
		static const TCHAR* BasePath = TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial");
		if (!Comp)
		{
			return;
		}
		if (UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, BasePath))
		{
			UMaterialInstanceDynamic* MID = UMaterialInstanceDynamic::Create(Base, Comp);
			MID->SetVectorParameterValue(TEXT("Color"), Color);
			Comp->SetMaterial(0, MID);
		}
	}

	UStaticMeshComponent* AddMeshRaw(AActor* Owner, USceneComponent* Parent, UStaticMesh* Mesh,
		const FVector& RelLocation, const FRotator& RelRotation, const FVector& Scale, bool bCollide)
	{
		check(Owner);
		UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(Owner);
		C->SetMobility(EComponentMobility::Movable);
		C->SetStaticMesh(Mesh);
		C->SetupAttachment(Parent ? Parent : Owner->GetRootComponent());
		C->SetRelativeLocationAndRotation(RelLocation, RelRotation);
		C->SetRelativeScale3D(Scale);
		C->SetCollisionProfileName(bCollide ? TEXT("BlockAll") : TEXT("NoCollision"));
		C->RegisterComponent();
		Owner->AddInstanceComponent(C);
		return C;
	}

	UStaticMeshComponent* AddMesh(AActor* Owner, USceneComponent* Parent, UStaticMesh* Mesh,
		const FVector& RelLocation, const FRotator& RelRotation, const FVector& SizeCm,
		const FLinearColor& Color, bool bCollide)
	{
		UStaticMeshComponent* C = AddMeshRaw(Owner, Parent, Mesh, RelLocation, RelRotation, SizeCm / 100.f, bCollide);
		Paint(C, Color);
		return C;
	}

	UStaticMeshComponent* AddCollider(AActor* Owner, USceneComponent* Parent, const FVector& RelLocation, const FVector& SizeCm)
	{
		UStaticMeshComponent* C = AddMeshRaw(Owner, Parent, Cube(), RelLocation, FRotator::ZeroRotator, SizeCm / 100.f, true);
		C->SetVisibility(false);
		return C;
	}

	void PlaceSegment(UStaticMeshComponent* Comp, const FVector& A, const FVector& B,
		float RadiusX, float RadiusY, const FVector& XHint)
	{
		FVector D = B - A;
		float Len = D.Size();
		const FVector Z = Len > KINDA_SMALL_NUMBER ? D / Len : FVector::UpVector;
		Len = FMath::Max(Len, 0.1f);

		FVector Hint = XHint.GetSafeNormal();
		if (Hint.IsNearlyZero() || FMath::Abs(FVector::DotProduct(Hint, Z)) > 0.98f)
		{
			Hint = FMath::Abs(Z.Z) < 0.9f ? FVector::UpVector : FVector::ForwardVector;
		}

		const FRotator Rot = FRotationMatrix::MakeFromZX(Z, Hint).Rotator();
		Comp->SetWorldLocationAndRotation((A + B) * 0.5f, Rot);
		Comp->SetWorldScale3D(FVector(RadiusX / 50.f, RadiusY / 50.f, Len / 100.f));
	}

	void PlaceSphere(UStaticMeshComponent* Comp, const FVector& Center, float Radius)
	{
		Comp->SetWorldLocation(Center);
		Comp->SetWorldScale3D(FVector(Radius / 50.f));
	}
}
