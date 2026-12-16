#include "BBBall.h"

#include "BBHoop.h"
#include "BBUtils.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "PhysicalMaterials/PhysicalMaterial.h"


ABBBall::ABBBall()
{
	PrimaryActorTick.bCanEverTick = false;

	Collision = CreateDefaultSubobject<USphereComponent>(TEXT("Collision"));
	Collision->InitSphereRadius(BBBallDims::Radius);
	Collision->SetCollisionProfileName(TEXT("PhysicsActor"));
	Collision->SetSimulatePhysics(false);
	Collision->SetNotifyRigidBodyCollision(true);
	Collision->BodyInstance.bUseCCD = true;
	Collision->SetLinearDamping(0.f);   // no drag -> the computed arc is exact
	Collision->SetAngularDamping(0.3f);
	Collision->SetMassOverrideInKg(NAME_None, 0.62f, true);
	SetRootComponent(Collision);

	Visual = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Visual"));
	Visual->SetupAttachment(Collision);
	Visual->SetCollisionProfileName(TEXT("NoCollision"));
}

void ABBBall::BeginPlay()
{
	Super::BeginPlay();

	BouncyMaterial = NewObject<UPhysicalMaterial>(this);
	BouncyMaterial->Restitution = 0.72f;
	BouncyMaterial->Friction = 0.6f;
	BouncyMaterial->bOverrideRestitutionCombineMode = true;
	BouncyMaterial->RestitutionCombineMode = EFrictionCombineMode::Max;
	Collision->SetPhysMaterialOverride(BouncyMaterial);

	Collision->OnComponentHit.AddDynamic(this, &ABBBall::OnBallHit);

	if (UStaticMesh* BallMesh = BB::LoadOptionalMesh(TEXT("/Game/Models/SM_Basketball.SM_Basketball")))
	{
		Visual->SetStaticMesh(BallMesh);
		const float Ext = BallMesh->GetBounds().BoxExtent.GetMax();
		Visual->SetRelativeScale3D(FVector(Ext > KINDA_SMALL_NUMBER ? BBBallDims::Radius / Ext : 1.f));
	}
	else
	{
		Visual->SetStaticMesh(BB::Sphere());
		Visual->SetRelativeScale3D(FVector(BBBallDims::Radius / 50.f));
		BB::Paint(Visual, FLinearColor(0.95f, 0.38f, 0.08f));
	}
}

void ABBBall::Hold(const FVector& WorldLocation)
{
	if (Collision->IsSimulatingPhysics())
	{
		Collision->SetPhysicsLinearVelocity(FVector::ZeroVector);
		Collision->SetPhysicsAngularVelocityInDegrees(FVector::ZeroVector);
		Collision->SetSimulatePhysics(false);
	}
	SetActorLocation(WorldLocation, false, nullptr, ETeleportType::TeleportPhysics);
}

void ABBBall::Launch(const FVector& Velocity, const FVector& AngularVelocityDeg)
{
	bTouchedHoop = false;
	Collision->SetSimulatePhysics(true);
	Collision->SetPhysicsLinearVelocity(Velocity);
	Collision->SetPhysicsAngularVelocityInDegrees(AngularVelocityDeg);
	Collision->WakeRigidBody();
}

void ABBBall::OnBallHit(UPrimitiveComponent* HitComp, AActor* OtherActor, UPrimitiveComponent* OtherComp,
	FVector NormalImpulse, const FHitResult& Hit)
{
	if (OtherActor && OtherActor->IsA<ABBHoop>())
	{
		bTouchedHoop = true;
	}
}
