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
			"Kismet",
			"ScriptDisassembler",
		]);
	}
}
