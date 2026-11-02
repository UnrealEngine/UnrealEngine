// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class SlateInspectorToolset : ModuleRules
	{
		public SlateInspectorToolset(ReadOnlyTargetRules Target) : base(Target)
		{
		// UE 5.9 compat (MCP-6): selects the 5.9 side of this module's compat hunks (Engine/Extras/UE59/ports/tools.md)
		PrivateDefinitions.Add("UE59_COMPAT=1");

			// SlateInspectorToolsetInputScope.cpp calls into FMacApplication, whose headers include Cocoa.
			if (Target.Platform == UnrealTargetPlatform.Mac)
			{
				bRequiresPlatformSDK = true;
			}

			PublicDependencyModuleNames.AddRange(
				new string[] {
					"ToolsetCore",
					"ToolsetRegistry",
					"ToolsetRegistryEditor",
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"ApplicationCore",
					"Core",
					"CoreUObject",
					"EditorSubsystem",
					"Engine",
					"ImageWrapper",
					"InputCore",
					"Slate",
					"SlateCore",
					"UnrealEd",
					"WidgetHelper",
				}
			);
		}
	}
}
