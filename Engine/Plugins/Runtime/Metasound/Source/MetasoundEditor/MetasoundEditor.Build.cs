// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

namespace UnrealBuildTool.Rules
{
	public class MetasoundEditor : ModuleRules
	{
		public MetasoundEditor(ReadOnlyTargetRules Target) : base(Target)
		{
			PrivateDependencyModuleNames.AddRange
			(
				new string[]
				{
					"AssetTools",
					"AppFramework",
					"AudioExtensions",
					"AudioSynesthesia",
					"BlueprintGraph",
					"ContentBrowser",
					"ContentBrowserAssetDataSource",
					"ContentBrowserData",
					"EditorWidgets",
					"Json",
					"Kismet",
					"KismetWidgets",
					"MetasoundEngine",
					"MetasoundFrontend",
					"MetasoundGenerator",
					"MetasoundGraphCore",
					"MetasoundStandardNodes",
					"Projects",
					"SignalProcessing",
					"SubobjectEditor",
					"ToolMenus",
					"ToolWidgets",
					"WaveTable",
					"WaveTableEditor"
				}
			);

			PublicDependencyModuleNames.AddRange
			(
				new string[]
				{
					"ApplicationCore",
					"AsyncFunctionResult",
					"AudioAnalyzer",
					"AudioEditor",
					"AudioMixer",
					"AudioWidgets",
					"AudioWidgetsCore",
					"AssetDefinition",
					"ClassViewer",
					"ContentBrowser",
					"Core",
					"CoreUObject",
					"DetailCustomizations",
					"EditorFramework",
					"EditorStyle",
					"EditorSubsystem",
					"Engine",
					"GraphEditor",
					"InputCore",
					"ModelViewViewModel",
					"PropertyEditor",
					"RenderCore",
					"Slate",
					"SlateCore",
					"StructUtilsEditor",
					"UMG",
					"UnrealEd"
				}
			);
		}
	}
}
