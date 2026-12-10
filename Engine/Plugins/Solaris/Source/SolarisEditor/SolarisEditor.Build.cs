// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;
using System.IO; // for Path

public class SolarisEditor : ModuleRules
{
	public SolarisEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"ProtoLem",
				"SolarisLoadCompiler",
				"VerseVMCodeGen",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"SolarisBridge",
				"Solaris",
				"VerseNative",
				"VerseAssist",
				"VerseWorkflowServer",

				"uLangUE",
				"uLangDigests",
				"VerseCompiler",
				"uLangCore",

				"AssetTools",
				"ApplicationCore",
				"EditorFramework",
				"UnrealEd",
				"Engine",
				"FileUtilities",
				"InputCore",
				"Slate",
				"SlateCore",
				
				"MessageLog",
				"JsonUtilities",
				"Json",

				"ClassViewer",
				"ContentBrowser",
				"ContentBrowserData",
				"ContentBrowserAliasDataSource",
				"ContentBrowserFileDataSource",
				"ContentBrowserAssetDataSource",
				"DetailCustomizations",
				"PropertyEditor",
				"DeveloperSettings",
				"LevelEditor",
				"Localization",
				"ToolMenus",
				"ToolWidgets",
				"WorkspaceMenuStructure",
				"Projects",
				"SourceControl",
				"SourceControlWindows",
				"AssetRegistry",
				"XmlParser",

				"AsyncFunctionResult",
				"EditorSubsystem",
				"ToolsetCore",
			}
		);

		CppCompileWarningSettings.SwitchUnhandledEnumeratorWarningLevel = WarningLevel.Error;
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;

		// This module needs AutoRTFM so disable the auto disable since its in a plugin.
		// The call to the delegate `OnObjectPropertyChanged` calls into here.
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;
	}
}
