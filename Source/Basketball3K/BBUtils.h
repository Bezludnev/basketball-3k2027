#pragma once

#include "CoreMinimal.h"

class AActor;
class UStaticMesh;
class UStaticMeshComponent;
class USceneComponent;
class UPrimitiveComponent;

// Small helpers to build the scene from engine BasicShapes at runtime (no .uasset needed).
namespace BB
{
	UStaticMesh* Cube();      // 100x100x100 cm, pivot in center
	UStaticMesh* Cylinder();  // diameter 100, height 100 (Z), pivot in center
	UStaticMesh* Sphere();    // diameter 100

	// Loads a mesh imported from SourceArt/Models (may be missing -> nullptr, no warning).
	UStaticMesh* LoadOptionalMesh(const TCHAR* ObjectPath);

	// Tints a BasicShapes mesh via a dynamic instance of BasicShapeMaterial ("Color" parameter).
	void Paint(UPrimitiveComponent* Comp, const FLinearColor& Color);

	// Creates, attaches and registers a mesh component tinted with Color. SizeCm = size for a 100cm basic shape.
	UStaticMeshComponent* AddMesh(AActor* Owner, USceneComponent* Parent, UStaticMesh* Mesh,
		const FVector& RelLocation, const FRotator& RelRotation, const FVector& SizeCm,
		const FLinearColor& Color, bool bCollide);

	// Same, but the mesh keeps its own materials (imported models).
	UStaticMeshComponent* AddMeshRaw(AActor* Owner, USceneComponent* Parent, UStaticMesh* Mesh,
		const FVector& RelLocation, const FRotator& RelRotation, const FVector& Scale, bool bCollide);

	// Invisible box that only collides. SizeCm = full size.
	UStaticMeshComponent* AddCollider(AActor* Owner, USceneComponent* Parent, const FVector& RelLocation, const FVector& SizeCm);

	// World-space placement of a 100cm basic shape stretched between A and B.
	// RadiusX/RadiusY are half-sizes across the segment; XHint orients the X half-size.
	void PlaceSegment(UStaticMeshComponent* Comp, const FVector& A, const FVector& B,
		float RadiusX, float RadiusY, const FVector& XHint);

	void PlaceSphere(UStaticMeshComponent* Comp, const FVector& Center, float Radius);
}
