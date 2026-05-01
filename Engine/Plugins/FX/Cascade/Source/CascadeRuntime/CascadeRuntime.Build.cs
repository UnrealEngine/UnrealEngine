// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class CascadeRuntime : ModuleRules
{
	public CascadeRuntime(ReadOnlyTargetRules Target) : base(Target)
	{
		//PublicIncludePathModuleNames.AddRange(
		//	new string[] {
		//		"DistCurveEditor",
		//		"UnrealEd",
		//	}
		//);

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"AppFramework",
				"Core",
				"CoreUObject",
				"InputCore",
				"Engine",
				"StateStream",
				//"Slate",
				//"SlateCore",
				//"DistCurveEditor",
				//"EditorFramework",
				//"ApplicationCore",
				//"UnrealEd",
				//"ToolMenus",
				"RHI",
				//"RenderCore",
				//"PhysicsCore"
			}
		);

		//DynamicallyLoadedModuleNames.AddRange(
		//	new string[] {
		//		"MainFrame",
		//		"PropertyEditor"
		//	}
		//);
	}
}
