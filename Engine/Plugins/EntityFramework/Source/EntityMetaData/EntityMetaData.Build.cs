// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class EntityMetaData : ModuleRules
	{
		public EntityMetaData(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Engine",
					"EditorSubsystem",
					"Entity",
					"VerseNative", // Entity's public headers expand Verse interop macros that call VERSENATIVE_API functions
				});

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"AssetRegistry", // FPackageReader, used to read package headers without loading them
					"UnrealEd",
				});
		}
	}
}
