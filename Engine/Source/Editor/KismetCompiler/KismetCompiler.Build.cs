// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
public class KismetCompiler : ModuleRules
{
	public KismetCompiler(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange([
			"BlueprintGraph",
			"Core",
			"CoreUObject",
			"Engine",
			"FieldNotification",
			"InputCore",
			"EditorFramework",
			"UnrealEd",
			"MovieScene",
			"MessageLog",
			"Projects",
			"HotReload",
			"ScriptDisassembler",
		]);

		// we only 'need' live coding so that we can clear cached
		// native visibility information when a live coding event
		// occurs:
		if (Target.bWithLiveCoding)
		{
			PrivateDependencyModuleNames.Add("LiveCoding");
		}
	}
}
