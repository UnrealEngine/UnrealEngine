// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
	public class UATHelper : ModuleRules
	{
		public UATHelper(ReadOnlyTargetRules Target) : base(Target)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"Core",
					"CoreUObject",
					"Engine",
					"InputCore",
					"Slate",
					"SlateCore",
					"GameProjectGeneration",
					"EditorFramework",
					"UnrealEd",
					"Analytics",
					"OutputLog",
					"Json"
				}
			);

			PrivateIncludePathModuleNames.AddRange([
				"MainFrame", // IMainFrameModule
				"MessageLog",
			]);
		}
	}
}
