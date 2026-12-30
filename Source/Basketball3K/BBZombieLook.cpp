#include "BBZombieLook.h"

#include "BBUtils.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ReferenceSkeleton.h"

namespace
{
	// Eye centers relative to the head bone in the reference pose, component space, cm (the body faces +Y)
	const FVector MannequinEye(3.4f, 11.5f, 7.f);
	const FVector SculptedEye(3.2f, 10.6f, 6.7f); // eye sockets of the mask: player.json of export_player.py
	const FVector MannequinEyeSize(3.2f);
	const FVector SculptedEyeSize(3.f, 1.6f, 1.7f); // narrow slits

	const FName TintParam(TEXT("Tint")), TintAmountParam(TEXT("TintAmount"));

	/** Sculpted player: repaints the skin parts, keeps the suit. */
	void RepaintSkin(USkeletalMeshComponent* Body, const FLinearColor& Tint)
	{
		const TArray<FName> Slots = Body->GetMaterialSlotNames();
		for (int32 i = 0; i < Slots.Num(); ++i)
		{
			const FString Slot = Slots[i].ToString();
			if (Slot.StartsWith(TEXT("Helmet")) || Slot.StartsWith(TEXT("Skin")) || Slot.StartsWith(TEXT("Suit")))
			{
				// The suit too: the neck belongs to it, and the black cloth stays black
				if (UMaterialInstanceDynamic* MID = Body->CreateAndSetMaterialInstanceDynamic(i))
				{
					MID->SetVectorParameterValue(TintParam, Tint * 3.f); // the paint multiplies the grey value of the texture
					MID->SetScalarParameterValue(TintAmountParam, 1.f);
				}
			}
		}
	}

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
		const bool bSculpted = BBZombieLook::IsSculpted(Body);
		const FVector& EyeAt = bSculpted ? SculptedEye : MannequinEye;
		UMaterialInterface* Glow = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Gym/M_Glow.M_Glow"), nullptr, LOAD_NoWarn | LOAD_Quiet);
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
			const FVector Eye = HeadCS.GetLocation() + FVector(Side * EyeAt.X, EyeAt.Y, EyeAt.Z);
			UStaticMeshComponent* C = BB::AddMesh(Body->GetOwner(), Body, BB::Sphere(), FVector::ZeroVector, FRotator::ZeroRotator,
				bSculpted ? SculptedEyeSize : MannequinEyeSize, Color, false);
			if (Glow)
			{
				UMaterialInstanceDynamic* MID = UMaterialInstanceDynamic::Create(Glow, C);
				MID->SetVectorParameterValue(TEXT("Color"), Color);
				C->SetMaterial(0, MID);
			}
			C->AttachToComponent(Body, FAttachmentTransformRules::KeepRelativeTransform, HeadBone);
			C->SetRelativeLocationAndRotation(HeadCS.InverseTransformPosition(Eye), HeadCS.GetRotation().Inverse()); // axes of the body
			C->SetCastShadow(false);
		}
	}
}

bool BBZombieLook::IsSculpted(const USkeletalMeshComponent* Body)
{
	const UMaterialInterface* Material = Body ? Body->GetMaterial(0) : nullptr;
	float Amount = 0.f;
	return Material && Material->GetScalarParameterValue(FHashedMaterialParameterInfo(TintAmountParam), Amount);
}

void BBZombieLook::Dress(USkeletalMeshComponent* Body, const FLinearColor& Tint, const FLinearColor& Eyes)
{
	if (Body)
	{
		if (IsSculpted(Body))
		{
			RepaintSkin(Body, Tint);
		}
		else
		{
			TintMaterials(Body, Tint);
		}
		AddEyes(Body, Eyes);
	}
}
