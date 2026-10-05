// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class BlueprintToolsets : ModuleRules
{
	public BlueprintToolsets(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"GraphDsl",
				"ToolsetRegistry",
			}
		);

		/** Kismet access stays behind FBlueprintDslOps. These private dependencies support the native
		 *  operations provider, palette lookup, and helpers that inspect live nodes. */
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"BlueprintEditorLibrary",
				"BlueprintGraph",
				/** Conformance tests register a native tag to exercise gameplay-tag switches.
				 *  The product code touches tag switches only through reflection. */
				"GameplayTags",
				// Input event entries (Key|F5, ...) construct and validate FKey identities.
				"InputCore",
				"UnrealEd",
			}
		);
	}
}
