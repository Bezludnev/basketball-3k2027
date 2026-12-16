using UnrealBuildTool;

public class Basketball3KTarget : TargetRules
{
	public Basketball3KTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Game;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("Basketball3K");
	}
}
