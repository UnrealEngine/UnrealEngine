// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
public class AudioEditor : ModuleRules
{
	public AudioEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		// This module subscribes to FCoreUObjectDelegates::OnObjectPropertyChanged, which can be broadcast inside an AutoRTFM transaction.
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

		PrivateDependencyModuleNames.AddRange
		(
			new string[]
			{
				"AsyncFunctionResult",
				"AudioExtensions",
				"AudioLinkEngine",
				"BlueprintGraph",
				"ContentBrowserData",
				"DeveloperSettings",
				"EditorSubsystem",
				"GameProjectGeneration",
				"MovieScene",
				"MovieSceneTracks",
				"SharedSettingsWidgets",
				"ToolMenus",
				"ToolWidgets",
				"UMG",
				"UMGEditor",
			}
		);

		PublicDependencyModuleNames.AddRange
		(
			new string[]
			{
				"ApplicationCore",
				"AssetDefinition",
				"AudioMixer",
				"ClassViewer",
				"ContentBrowser",
				"Core",
				"CoreUObject",
				"DetailCustomizations",
				"EditorFramework",
				"Engine",
				"GraphEditor",
				"InputCore",
				"Kismet",
				"Landscape",
				"LevelEditor",
				"PropertyEditor",
				"RenderCore",
				"SignalProcessing",
				"Slate",
				"SlateCore",
				"UnrealEd",
			}
		);

		PrivateIncludePathModuleNames.AddRange
		(
			new string[]
			{
				"AssetTools",
				"DerivedDataCache",
				"WorkspaceMenuStructure",
			}
		);

		if (Target.IsInPlatformGroup(UnrealPlatformGroup.Windows))
		{
			PublicDefinitions.Add("ENABLE_AUDIO_DEVICE_EDITOR_SETTINGS=1");
		}
		else
		{
			PublicDefinitions.Add("ENABLE_AUDIO_DEVICE_EDITOR_SETTINGS=0");
		}
	}
}
