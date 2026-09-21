// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class AutomationTestToolset : ModuleRules
	{
		public AutomationTestToolset(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[] {
					"AsyncFunctionResult",
					"ToolsetCore",
					"ToolsetRegistry",
					"ToolsetRegistryEditor",
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"AutomationController",
					"AutomationTest",
					"Core",
					"CoreUObject",
					"EditorSubsystem",
					"Engine",
					"SessionServices",
					"UnrealEd",
				}
			);
		}
	}
}
