#include "BBMoveSet.h"

#include "Animation/AnimSequence.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"

UBBMoveSet::UBBMoveSet()
{
	// Defaults: UE5 mannequin from the engine templates + CMU mocap retargeted onto it (Tools/unreal/retarget_mocap.py).
	// Dribble 06_06: one hand, steady ~0.78 s rhythm, body nearly in place. Shot 124_05: jump shot.
	// Third-party content is git-ignored, so these are soft paths: missing assets just disable the feature that needs them.
	Mesh = TSoftObjectPtr<USkeletalMesh>(FSoftObjectPath(TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple")));
	Idle = TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/Characters/Mannequins/Anims/Unarmed/MM_Idle.MM_Idle")));
	JogFwd = TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Jog/MF_Unarmed_Jog_Fwd.MF_Unarmed_Jog_Fwd")));
	JogBwd = TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Jog/MF_Unarmed_Jog_Bwd.MF_Unarmed_Jog_Bwd")));
	JogLeft = TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Jog/MF_Unarmed_Jog_Left.MF_Unarmed_Jog_Left")));
	JogRight = TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Jog/MF_Unarmed_Jog_Right.MF_Unarmed_Jog_Right")));
	Dribble = TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/Mocap/CMU/CMU_06_06.CMU_06_06")));
	Shot = TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/Mocap/CMU/CMU_124_05.CMU_124_05")));
}

const UBBMoveSet* UBBMoveSet::Resolve(const TSoftObjectPtr<UBBMoveSet>& Preferred)
{
	FString Override;
	if (FParse::Value(FCommandLine::Get(), TEXT("MoveSet="), Override) && !Override.IsEmpty())
	{
		// Accept "/Game/Dir/DA_X" as well as the full object path "/Game/Dir/DA_X.DA_X"
		if (!Override.Contains(TEXT(".")))
		{
			Override += TEXT(".") + FPackageName::GetShortName(Override);
		}
		if (const UBBMoveSet* FromCmd = LoadObject<UBBMoveSet>(nullptr, *Override, nullptr, LOAD_NoWarn | LOAD_Quiet))
		{
			UE_LOG(LogTemp, Log, TEXT("[Basketball3K] Move set from the command line: %s"), *FromCmd->GetPathName());
			return FromCmd;
		}
		UE_LOG(LogTemp, Warning, TEXT("[Basketball3K] -MoveSet=%s not found"), *Override);
	}
	if (!Preferred.IsNull())
	{
		if (const UBBMoveSet* Asset = Preferred.LoadSynchronous())
		{
			UE_LOG(LogTemp, Log, TEXT("[Basketball3K] Move set: %s"), *Asset->GetPathName());
			return Asset;
		}
		UE_LOG(LogTemp, Warning, TEXT("[Basketball3K] Move set %s not found, using the defaults"), *Preferred.ToString());
	}
	return GetDefault<UBBMoveSet>();
}
