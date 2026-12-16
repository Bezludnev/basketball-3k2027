using UnrealBuildTool;

public class Basketball3KEditorTarget : TargetRules
{
	public Basketball3KEditorTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Editor;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("Basketball3K");
	}
}
