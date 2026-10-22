// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseAssetsEditor : ModuleRules
{
	public VerseAssetsEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AppFramework",
				"AssetDefinition",
				"AssetRegistry",
				"BlueprintGraph",
				"Core",
				"CoreUObject",
				"DetailCustomizations",
				"EditorFramework",
				"DeveloperSettings",
				"Engine",
				"EnhancedInput",
				"EditorWidgets",
				"Kismet",
				"KismetWidgets",
				"InputCore",
				"LocalizableMessage",
				"MaterialEditor",
				"NetCore",
				"Niagara",
				"NiagaraEditor",
				"Projects",
				"PropertyEditor",
				"SlateCore",
				"Slate",
				"Solaris",
				"SolarisBridge",
				"SolarisEditor",
				"SolarisLoadCompiler",
				"ToolMenus",
				"ToolWidgets",
				"uLangCore",
				"UnrealEd",
				"Verse",
				"VerseColors",
				"VerseNative",
				"VerseAssets",
				"VerseSpatialMath",
				"EpicGamesTemporary",
			}
		);

		if (Target.bBuildEditor)
		{
			RuntimeDependencies.Add("$(EngineDir)/Restricted/NotForLicensees/Plugins/Verse/VerseEngine/Content/Icons/...", StagedFileType.UFS);
		}

		SetupVerse();
	}
}
