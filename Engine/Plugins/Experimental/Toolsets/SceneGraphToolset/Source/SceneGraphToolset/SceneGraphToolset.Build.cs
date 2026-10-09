// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class SceneGraphToolset : ModuleRules
{
	public SceneGraphToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
			}
			);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AssetRegistry",
				// In this stream Kismet2/KismetEditorUtilities.h is a BlueprintGraph public header and FKismetEditorUtilities is
				// BLUEPRINTGRAPH_API; UnrealEd only dynamically loads BlueprintGraph and does not re-export it. The automation
				// tests call FKismetEditorUtilities::CreateBlueprint to build transient prefab fixtures.
				"BlueprintGraph",
				"CoreUObject",
				"Engine",
				"ToolsetRegistry",
				"UnrealEd",

				// Scene Graph
				"Component",
				"Entity",
				"EntityEditor",
				"EntityLevel",

				// MeshEntityComponent.h declares Verse structs whose static initialisers reference the VerseNative
				// interop statics, so anything that includes it links against VerseNative
				"VerseNative",
			}
			);
	}
}
