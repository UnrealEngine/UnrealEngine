// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class MassAIBehaviorEditor : ModuleRules
	{
		public MassAIBehaviorEditor(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicIncludePaths.AddRange(
			new string[] {
			}
			);

			PrivateIncludePathModuleNames.AddRange(
			new string[] {
				"Settings",
			}
			);

			PublicDependencyModuleNames.AddRange(
			new string[] {
			}
			);

			PrivateDependencyModuleNames.AddRange(
			new string[] {
				"AIModule",
				"AppFramework",
				"Core",
				"EditorSubsystem",
				"CoreUObject",
				"Engine",
				"InputCore",
				"PropertyEditor",
				"MassAIBehavior",
				"MassCore",
				"MassEntity",
				"Slate",
				"SlateCore",
				"UnrealEd",
			}
			);
		}

	}
}
