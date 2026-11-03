// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
public class BlueprintEditorLibrary : ModuleRules
{
	public BlueprintEditorLibrary(ReadOnlyTargetRules Target) : base(Target)
	{		
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"BlueprintGraph"
			}
		);
			
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AnimGraph",
				"AssetTools",
				"CoreUObject",
				"EditorSubsystem",
				"Engine",
				"InputCore",
				"Json",
				"JsonUtilities",
				"KismetCompiler", // UE 5.9 compat (MCP-30): UE6 deleted the KismetCompiler module (55683557); 5.8 still has it
				"Projects",
				"UnrealEd",
			}
		);
	}
}
