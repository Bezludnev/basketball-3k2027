using UnrealBuildTool;

public class Basketball3K : ModuleRules
{
	public Basketball3K(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "InputCore", "PhysicsCore", "AnimationCore" });
		PrivateDependencyModuleNames.AddRange(new string[] { "Slate", "SlateCore" }); // settings panel
	}
}
