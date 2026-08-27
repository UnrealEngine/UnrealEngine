// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class ProceduralVegetation : ModuleRules
	{
		public ProceduralVegetation(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

			// Every module listed here is included from a Public header, so consumers of this module resolve them transitively.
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
				// Headers only, no link dependency. ELevelViewportType is a bare UENUM used purely as a
				// by-value return type, and no UPROPERTY has that type, so UHT emits no StaticEnum<>
				// reference and there is no symbol to resolve.
				PublicIncludePathModuleNames.Add("UnrealEd");
			}
		}
	}
}