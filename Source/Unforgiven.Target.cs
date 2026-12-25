using UnrealBuildTool;

public class UnforgivenTarget : TargetRules
{
	public UnforgivenTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Game;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("Unforgiven");
	}
}
