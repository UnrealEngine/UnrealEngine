// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
	public class GameplayDebuggerEditor : ModuleRules
	{
		public GameplayDebuggerEditor(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[] {
					"Core",
					"CoreUObject",
					"Engine",
					"GameplayDebugger",
					"ToolsetCore",
				});

			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"AsyncFunctionResult",
					"RenderCore",
					"InputCore",
					"SlateCore",
					"Slate",
					"DeveloperSettings",
				});
			
			if (Target.Configuration != UnrealTargetConfiguration.Shipping)
			{
				PrivateDependencyModuleNames.Add("DrawPrimitiveDebugger");
			}
/*
			PrivateIncludePaths.AddRange(
				new string[] {
					"Developer/Settings/Public",
				});
*/
			if (Target.bBuildEditor)
			{
				PrivateDependencyModuleNames.AddRange(
					new string[] {
						
						"EditorSubsystem",
						"EditorFramework",
						"UnrealEd",
						"LevelEditor",
						"PropertyEditor",
					});
			}

			if (Target.bUseGameplayDebuggerCore)
			{
				PrecompileForTargets = PrecompileTargetsType.Any;
			}
		}
	}
}
