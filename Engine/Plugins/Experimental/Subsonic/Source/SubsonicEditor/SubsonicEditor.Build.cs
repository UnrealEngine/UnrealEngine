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
				"AudioWidgets",
				"BlueprintGraph",
				"ContentBrowser",
				"EditorSubsystem",
				"Engine",
				"GameplayTags",
				"GameplayTagsEditor",
				"InputCore",
				"PropertyBindingUtils",
				"PropertyBindingUtilsEditor",
				"PropertyEditor",
				"Slate",
				"SlateCore",
				"Subsonic",
				"ToolWidgets",
				"UnrealEd"
			}
		);

		bAllowUETypesInNamespaces = true;
	}
}
