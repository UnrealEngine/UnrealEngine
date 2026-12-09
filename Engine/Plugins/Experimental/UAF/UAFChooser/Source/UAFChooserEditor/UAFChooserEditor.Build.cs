// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool.Rules
{
	public class UAFChooserEditor : ModuleRules
	{
		public UAFChooserEditor(ReadOnlyTargetRules Target) : base(Target)
		{
			// This module subscribes to FCoreUObjectDelegates::OnObjectPropertyChanged, which can be broadcast inside an AutoRTFM transaction.
			AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"CoreUObject",
					"Engine",
					"UnrealEd",
					"InputCore",
					"SlateCore",
					"Slate",
					"Chooser",
					"ChooserEditor",
					"UAF", 
					"UAFEditor", 
					"UAFUncookedOnly",
					"UAFAnimGraph",
					"UAFAnimNode",
					"UAFAnimGraphUncookedOnly",
					"UAFChooser",
					"Settings",
					"StructUtilsEditor",
					"WorkspaceEditor", 
					"EditorWidgets", 
					"MessageLog", 
					"AssetDefinition",
					"RigVM",
					"RigVMDeveloper",
					"ToolMenus", 
					"RigVMEditor",
					"GraphEditor",
					"Persona",
					"PropertyEditor",
					"PropertyBindingUtils",
					"TraceAnalysis",
					"TraceLog",
					"TraceServices",
					"TraceInsights",
					"RewindDebuggerInterface",
					"GameplayInsights",
					"BlueprintGraph",
					"ToolWidgets",
					"EditorFramework",
					"Kismet",
					"UAFChooserUncookedOnly",
					"UAFAnimNodeEditor", "ProxyTable",
					"AssetRegistry",
					"AssetTools",
				}
			);
		}
	}
}
