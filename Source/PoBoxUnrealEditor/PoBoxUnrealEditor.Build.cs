using UnrealBuildTool;

// Editor-only helpers the content scripts call (Scripts/build_query_physics.py) and the editor-context automation tests.
public class PoBoxUnrealEditor : ModuleRules
{
	public PoBoxUnrealEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine" });
		PrivateDependencyModuleNames.AddRange(new string[] { "UnrealEd", "PhysicsUtilities", "AssetRegistry", "PhysicsCore" });
	}
}
