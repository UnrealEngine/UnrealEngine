// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

/**
 * Core module for semantic search service
 * Provide the key system for the queries and management of the generation of the embeddings
 *
 * Any ui or higher level logic should go in another module
 */
public class SemanticSearch : ModuleRules
{
	public SemanticSearch(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AnimGraph",
				"AssetRegistry",
				"Core",
				"CoreUObject",
				"DeveloperSettings",
				"Engine",
				"FAISS",
				"HTTP",
				"ImageCore",
				"ImageWrapper",
				"Json",
				"JsonUtilities",
				"PCG",
				"PhysicsCore",
				"Projects",
				"RHI",
				"RenderCore",
				"Slate",
				"SlateCore",
			});

		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"ContentBrowser",
					"LevelEditor",
					"PCGToolset",
					"UnrealEd",
				});
		}

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"DerivedDataCache",
			});

		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			// Windows Media Foundation Sink Writer (used by SequenceToVideo.cpp).
			PublicSystemLibraries.AddRange(new string[] { "mfplat.lib", "mfreadwrite.lib", "mfuuid.lib" });
		}
	}
}
