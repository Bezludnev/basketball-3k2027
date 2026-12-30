#include "BBZombieLook.h"

#include "BBUtils.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ReferenceSkeleton.h"

namespace
{
	// Eye centers relative to the head bone in the mannequin's reference pose, component space, cm (it faces +Y)
	constexpr float EyeSide = 3.4f, EyeForward = 11.5f, EyeUp = 7.f;
	constexpr float EyeSize = 3.2f;

	void TintMaterials(USkeletalMeshComponent* Body, const FLinearColor& Tint)
	{
		for (int32 i = 0; i < Body->GetNumMaterials(); ++i)
		{
			UMaterialInstanceDynamic* MID = Body->CreateAndSetMaterialInstanceDynamic(i);
			if (!MID)
			{
				continue;
			}
			// The mannequin's materials differ between engine versions: tint whatever colour parameters they have
			TArray<FMaterialParameterInfo> Infos;
			TArray<FGuid> Ids;
			MID->GetAllVectorParameterInfo(Infos, Ids);
			for (const FMaterialParameterInfo& Info : Infos)
			{
				const FString Name = Info.Name.ToString();
				const bool bColor = Name.Contains(TEXT("Color")) || Name.Contains(TEXT("Tint")) || Name.Contains(TEXT("Paint"));
				UE_LOG(LogTemp, Log, TEXT("[Basketball3K] Zombie material %d parameter %s%s"), i, *Name, bColor ? TEXT(" (tinted)") : TEXT(""));
				if (bColor)
				{
					MID->SetVectorParameterValue(Info.Name, Tint);
				}
			}
		}
	}

	void AddEyes(USkeletalMeshComponent* Body, const FLinearColor& Color)
	{
		const USkeletalMesh* Mesh = Body->GetSkeletalMeshAsset();
		if (!Mesh)
		{
			return;
		}
		const FName HeadBone(TEXT("head"));
		const FReferenceSkeleton& Ref = Mesh->GetRefSkeleton();
		int32 Bone = Ref.FindBoneIndex(HeadBone);
		if (Bone == INDEX_NONE)
		{
			return;
		}
		FTransform HeadCS = FTransform::Identity;
		for (; Bone != INDEX_NONE; Bone = Ref.GetParentIndex(Bone))
		{
			HeadCS = HeadCS * Ref.GetRefBonePose()[Bone];
		}
		for (const float Side : { -1.f, 1.f })
		{
			const FVector Eye = HeadCS.GetLocation() + FVector(Side * EyeSide, EyeForward, EyeUp);
			UStaticMeshComponent* C = BB::AddMesh(Body->GetOwner(), Body, BB::Sphere(), FVector::ZeroVector, FRotator::ZeroRotator,
				FVector(EyeSize), Color, false);
			C->AttachToComponent(Body, FAttachmentTransformRules::KeepRelativeTransform, HeadBone);
			C->SetRelativeLocation(HeadCS.InverseTransformPosition(Eye));
			C->SetCastShadow(false);
		}
	}
}

void BBZombieLook::Dress(USkeletalMeshComponent* Body, const FLinearColor& Tint, const FLinearColor& Eyes)
{
	if (Body)
	{
		TintMaterials(Body, Tint);
		AddEyes(Body, Eyes);
	}
}
