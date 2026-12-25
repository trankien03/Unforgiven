using UnrealBuildTool;

public class UnforgivenEditorTarget : TargetRules
{
	public UnforgivenEditorTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Editor;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("Unforgiven");
	}
}
