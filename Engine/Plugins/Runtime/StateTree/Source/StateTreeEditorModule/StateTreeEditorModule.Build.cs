// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool.Rules
{
	public class StateTreeEditorModule : ModuleRules
	{
		public StateTreeEditorModule(ReadOnlyTargetRules Target) : base(Target)
		{
			CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Warning;

			bAllowUETypesInNamespaces = true;

			PublicIncludePaths.AddRange(
			new string[] {
			}
			);

			PublicDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
				"Engine",
				"InputCore",
				"AssetTools",
				"EditorFramework",
				"UnrealEd",
				"Slate",
				"SlateCore",
				"EditorStyle",
				"PropertyEditor",
				"StateTreeDeveloper",
				"StateTreeModule",
				"SourceControl",
				"Projects",
				"BlueprintGraph",
				"PropertyBindingUtils",
				"PropertyBindingUtilsEditor",
				"PropertyAccessEditor",
				"StructUtilsEditor",
				"GameplayTags",
				"EditorSubsystem"
			}
			);

			PrivateDependencyModuleNames.AddRange(
			new string[] {
				"AssetDefinition",
				"RenderCore",
				"GraphEditor",
				"KismetWidgets",
				"PropertyPath",
				"SourceCodeAccess",
				"ToolMenus",
				"ToolWidgets",
				"TraceAnalysis",
				"TraceLog",
				"TraceServices",
				"ApplicationCore",
				"DeveloperSettings",
				"GameplayInsights",
				"RewindDebuggerInterface",
				"DetailCustomizations",
				"AppFramework",
				"Kismet",
				"EditorInteractiveToolsFramework",
				"EditorWidgets",
				"InteractiveToolsFramework",
				"TimeManagement",
			}
			);

			PrivateIncludePathModuleNames.AddRange(new string[] {
				"MessageLog",
				"LevelEditor",
			});

			// Allow debugger trace analysis tools on all non-shipping desktop targets and shipping editors
			if ((Target.Configuration != UnrealTargetConfiguration.Shipping || Target.bBuildEditor)
				&& Target.Platform.IsInGroup(UnrealPlatformGroup.Desktop))
			{
				PublicDefinitions.Add("WITH_STATETREE_TRACE_DEBUGGER=1");
			}
			else
			{
				PublicDefinitions.Add("WITH_STATETREE_TRACE_DEBUGGER=0");
			}
		}
	}
}
