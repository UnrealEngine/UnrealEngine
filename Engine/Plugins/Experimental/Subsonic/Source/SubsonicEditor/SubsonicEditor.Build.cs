// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class SubsonicEditor : ModuleRules
{
	public SubsonicEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject"
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AssetDefinition",
				"AudioEditor",
				"AudioExtensions",
				"AudioMixer",
				"AudioWidgets",
				"BlueprintGraph",
				"ContentBrowser",
				"EditorFramework",
				"EditorSubsystem",
				"Engine",
				"GameplayTags",
				"GameplayTagsEditor",
				"GraphEditor",
				"InputCore",
				"KismetCompiler",
				"MetasoundEditor",
				"MetasoundFrontend",
				"MetasoundGraphCore",
				"PropertyBindingUtils",
				"PropertyBindingUtilsEditor",
				"PropertyEditor",
				"Slate",
				"SlateCore",
				"StructUtilsEditor",
				"SubsonicCore",
				"SubsonicEngine",
				"ToolWidgets",
				"UnrealEd"
			}
		);

		bAllowUETypesInNamespaces = true;
	}
}
