// DEADFALL - Quarantine Sector 07

using UnrealBuildTool;

public class DeadfallEditorTarget : TargetRules
{
	public DeadfallEditorTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Editor;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("Deadfall");
	}
}
