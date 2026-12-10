// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

namespace UnrealBuildTool.Rules
{
	public class InstancedActorsTestSuite : ModuleRules
	{
		public InstancedActorsTestSuite(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

			PublicDependencyModuleNames.AddRange(
				new string[] {
					"Core",
					"CoreUObject",
					"Engine",
					"InstancedActors",
					"MassRepresentation",
					"AITestSuite",
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"MassCore",
					"MassCommon",
					"MassSpawner",
					"MassRepresentation",
					"MassLOD",
					"MassActors",
					"AssetRegistry",
					"GameplayTags",
					"NetCore",
					"IrisCore",
				}
			);

			if (Target.bBuildEditor)
			{
				// the scripting tests drive the editor scripting library, the level editor selection and the transaction buffer
				PrivateDependencyModuleNames.AddRange(
					new string[] {
						"UnrealEd",
						"InstancedActorsEditor",
						"AssetTools",
					}
				);
			}
		}
	}
}
