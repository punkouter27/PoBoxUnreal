using UnrealBuildTool;

public class PoBoxUnrealTarget : TargetRules
{
	public PoBoxUnrealTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Game;
		DefaultBuildSettings = BuildSettingsVersion.V7;
		IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_8;
		ExtraModuleNames.Add("PoBoxUnreal");
	}
}
