// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class PackedMeshEditor : ModuleRules
	{
		public PackedMeshEditor(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

			PublicDependencyModuleNames.AddRange(
				new string[] {
					"Core",
					"CoreUObject",
					"Engine",
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"AssetDefinition",
					"Component",
					"Entity",
					"EntityEditor",
					"PackedMesh",
					"UnrealEd",
					"VerseAssets",
					"VerseNative",
				}
			);
		}
	}
}
