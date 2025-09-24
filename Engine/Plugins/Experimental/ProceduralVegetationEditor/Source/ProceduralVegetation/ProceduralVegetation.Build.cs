// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class ProceduralVegetation : ModuleRules
	{
		public ProceduralVegetation(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"DynamicWind"
				});

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Chaos",
					"Engine",
					"RenderCore",
					"GeometryCore",
					"GeometryFramework",
					"GeometryScriptingCore",
					"Json",
					"JsonUtilities",
					"MeshDescription",
					"MeshConversion",
					"PlanarCut",
					"SkeletalMeshDescription",
					"StaticMeshDescription",
					"ModelingComponents",
					"PCG", // ... add private dependencies that you statically link with here ...	
				}
			);
			
			if (Target.Type == TargetRules.TargetType.Editor)
			{
				PrivateDependencyModuleNames.AddRange(
					new string[]
					{
						"DynamicWindEditor"
					});
			}
		}
	}
}
