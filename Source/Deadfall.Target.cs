// DEADFALL - Quarantine Sector 07

using UnrealBuildTool;

public class DeadfallTarget : TargetRules
{
	public DeadfallTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Game;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("Deadfall");
	}
}
