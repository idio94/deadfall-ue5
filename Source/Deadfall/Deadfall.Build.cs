// DEADFALL - Quarantine Sector 07

using UnrealBuildTool;

public class Deadfall : ModuleRules
{
	public Deadfall(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"InputCore",
			"Slate",
			"SlateCore",
			"UMG",
			"AIModule",
			"NavigationSystem",
			"AssetRegistry"
		});
	}
}
