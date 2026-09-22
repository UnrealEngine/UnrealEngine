// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class DataflowNodes : ModuleRules
	{
		public DataflowNodes(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"ChaosCore",
					"Chaos",
					"DataflowCore",
					"DataflowEngine",
					"DataflowEnginePlugin",
					"Engine",
					"MeshConversion",
					"MeshDescription",
					"SkeletalMeshDescription",
					"GeometryCore",
					"DynamicMesh"
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"DynamicMesh",
					"GeometryFramework",
					"ImageCore",
					"InputCore",
					"ModelingComponents",
					"MeshConversionEngineTypes",
					"Slate",
					"SlateCore",
					"StaticMeshDescription",
				}
			);

			if (Target.bCompileAgainstEditor)
			{
				PrivateDependencyModuleNames.AddRange(
					new string[]
					{
						"SkeletalMeshUtilitiesCommon",
						"PropertyEditor",
					}
				);
			}
		}
	}
}
