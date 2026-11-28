using UnrealBuildTool;

public class PoBoxUnrealEditorTarget : TargetRules
{
	public PoBoxUnrealEditorTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Editor;
		DefaultBuildSettings = BuildSettingsVersion.V7;
		IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_8;
		ExtraModuleNames.Add("PoBoxUnreal");
		ExtraModuleNames.Add("PoBoxUnrealEditor");
	}
}
