// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool.Rules
{
	public class ProceduralVegetation : ModuleRules
	{
		public ProceduralVegetation(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

			// Every module listed here is included from a Public or Internal header, so consumers of this module resolve them transitively.
			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Chaos",
					"Core",
					"CoreUObject",
					"DynamicWind",
					"Engine",
					"GeometryCore",
					"PCG",
					"RenderCore"
				});

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"AssetRegistry",
					"ChaosCore",
					"GeometryFramework",
					"Json",
					"JsonUtilities",
					"MeshConversion",
					"MeshDescription",
					"MeshConversionEngineTypes",
					"ModelingComponents",
					"SkeletalMeshDescription",
					"StaticMeshDescription",
					"RHI",
					"Projects",
					"ImageCore"
				}
			);

			if (Target.bBuildEditor == true)
			{
				PrivateDependencyModuleNames.AddRange(
					new string[]
					{
						"AssetTools",
						"DynamicWindEditor",
						"UnrealEd"
					});
			}
		}
	}
}
