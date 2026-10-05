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
		bool bUseShippedCodebook = Target.AdditionalProperties.GetProperty("SemanticSearchUseShippedCodebook") == "1";
		PrivateDefinitions.Add("SEMANTICSEARCH_USE_SHIPPED_CODEBOOK=" + (bUseShippedCodebook ? "1" : "0"));

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AnimGraph",
				"AnimGraphRuntime",
				"AssetRegistry",
				"AssetTools",
				"ContentBrowser",
				"ContentBrowserData",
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
				"LevelEditor",
				"Niagara",
				"PCG",
				"PhysicsCore",
				"Projects",
				"RHI",
				"RenderCore",
				"Slate",
				"SlateCore",
				"UnrealEd",
				"UserAssetTagsEditor",
				"BlueprintGraph",
			});

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"DerivedDataCache",
			});

		PrivateIncludePathModuleNames.AddRange(
			new string[]
			{
				"AudioEditor",
			});

		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			// Windows Media Foundation Sink Writer (used by SequenceToVideo.cpp).
			PublicSystemLibraries.AddRange(new string[] { "mfplat.lib", "mfreadwrite.lib", "mfuuid.lib" });
		}
	}
}
