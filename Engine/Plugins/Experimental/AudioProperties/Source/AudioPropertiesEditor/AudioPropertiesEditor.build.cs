// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;
using System.IO;

namespace UnrealBuildTool.Rules
{
	public class AudioPropertiesEditor : ModuleRules
	{
		public AudioPropertiesEditor(ReadOnlyTargetRules Target) : base(Target)
		{
			// This module subscribes to FCoreUObjectDelegates::OnObjectPropertyChanged, which can be broadcast inside an AutoRTFM transaction.
			AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

			PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

			PublicDependencyModuleNames.AddRange(
				new string[] 
				{
					"AudioExtensions",
					"AudioProperties",
					"AssetDefinition",
					"ContentBrowser",
					"Core",
					"CoreUObject",
					"Engine",
					"InputCore",
					"PropertyEditor",
					"Slate",
					"SlateCore",
					"ToolMenus",
					"StructUtilsEditor",
					"UnrealEd"
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[] 
				{
					"AssetDefinition",
					"AssetRegistry",
					"AudioEditor",
					"BlueprintGraph",
					"EditorFramework",
					"SourceControl",
					"WorkspaceMenuStructure"
				}
			);
		}
	}
}