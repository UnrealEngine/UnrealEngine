// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;
using System.IO;
using UnrealBuildTool.Rules;

public class CaptureManagerEditorSettings : ModuleRules
{
	public CaptureManagerEditorSettings(ReadOnlyTargetRules Target) : base(Target)
	{
		// Callbacks bound to the IModularFeatures registration and unregistration events require AutoRTFM instrumentation.
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"CaptureUtils"
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"AssetTools",
			"DeveloperSettings",
			"CaptureDataConverter",
			"CaptureManagerStyle",
			"EditorScriptingUtilities",
			"LiveLinkHubCaptureMessaging",
			"LiveLinkHubExportServer",
			"LiveLinkHubMessaging",
			"LiveLinkInterface",
			"NamingTokens",
			"PropertyEditor",
			"Slate",
			"SlateCore",
			"Settings",
			"ToolMenus",
			"UnrealEd"
		});

		ShortName = "CapManEdSet";
	}
}
