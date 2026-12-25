using UnrealBuildTool;

public class Unforgiven : ModuleRules
{
	public Unforgiven(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"ApplicationCore",   // input devices, for -MenuTest
			"Core",
			"CoreUObject",
			"Engine",
			"InputCore",
			"ImageCore",   // shrinks the pictures
			"RenderCore",  // the plain white texture the skill effects are drawn with
			"Slate",       // text in a real font file, with outlines
			"SlateCore",
			"Json"   // reads Content/ProtoData/combat.json
		});
	}
}
