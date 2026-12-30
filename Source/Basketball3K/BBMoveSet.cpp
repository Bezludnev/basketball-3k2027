#include "BBMoveSet.h"

#include "Animation/AnimSequence.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"

UBBMoveSet::UBBMoveSet()
{
	// Defaults: UE5 mannequin from the engine templates + CMU mocap retargeted onto it (Tools/unreal/retarget_mocap.py).
	// Windows picked by analysing the takes (contacts, travel, facing): see the log lines "Dribble clip ..." at start.
	// Third-party content is git-ignored, so these are soft paths: missing assets just disable the feature that needs them.
	// Mesh: the player sculpted in Blender (Tools/blender/export_player.py), on the mannequin's skeleton
	Mesh = TSoftObjectPtr<USkeletalMesh>(FSoftObjectPath(TEXT("/Game/Player/SKM_Player.SKM_Player")));
	FallbackMesh = TSoftObjectPtr<USkeletalMesh>(FSoftObjectPath(TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple")));
	Idle = TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/Characters/Mannequins/Anims/Unarmed/MM_Idle.MM_Idle")));
	JogFwd = TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Jog/MF_Unarmed_Jog_Fwd.MF_Unarmed_Jog_Fwd")));
	JogBwd = TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Jog/MF_Unarmed_Jog_Bwd.MF_Unarmed_Jog_Bwd")));
	JogLeft = TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Jog/MF_Unarmed_Jog_Left.MF_Unarmed_Jog_Left")));
	JogRight = TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Jog/MF_Unarmed_Jog_Right.MF_Unarmed_Jog_Right")));
	auto Clip = [](const TCHAR* Name)
	{
		return TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(FString::Printf(TEXT("/Game/Mocap/CMU/%s.%s"), Name, Name)));
	};
	auto Move = [&Clip](const TCHAR* Name, float Start, float End, bool bMirror)
	{
		FBBDribbleMove M;
		M.Clip = Clip(Name);
		M.Window = FVector2D(Start, End);
		M.bMirror = bMirror;
		return M;
	};
	// In place: the right-hand pound dribble before a free throw (3 contacts, 0.48 s apart, root still)
	Dribble = Clip(TEXT("CMU_124_04"));
	DribbleWindow = FVector2D(1.2f, 2.9f);
	DribbleMoves = {
		Move(TEXT("CMU_06_05"), 0.f, 3.1f, false),  // forward, ~1.3 m/s, both hands
		Move(TEXT("CMU_06_06"), 0.f, 3.3f, false),  // backpedal, ~1.3 m/s, right hand
		Move(TEXT("CMU_06_09"), 0.f, 2.5f, false),  // shuffle left, ~1.5 m/s
		Move(TEXT("CMU_06_09"), 0.f, 2.5f, true),   // shuffle right (no such take: the left one mirrored)
	};
	Shot = Clip(TEXT("CMU_124_05"));    // jump shot
	Layup = Clip(TEXT("CMU_124_06"));   // right-hand layup, run-in ~3.7 m, take-off 3.05 s, release 3.37 s
	LayupLeadIn = 1.0f;                 // from the start of the run-in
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
