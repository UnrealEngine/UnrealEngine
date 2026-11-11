// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class PCGMeshPartitionInterop : ModuleRules
	{
		public PCGMeshPartitionInterop(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
			bAllowUETypesInNamespaces = true;

			PublicDependencyModuleNames.AddRange(
				new string[] {
					"ComputeFramework",
					"Core",
					"CoreUObject",
					"Engine",
					"Landscape",
					"PCG",
					"PCGCompute",
					"PCGMeshPartitionInteropCompute",
					"MeshPartition",
					"GeometryCore",
					"GeometryFramework",
					"PCGGeometryScriptInterop", // UPCGDynamicMeshData
					"RenderCore",
					"RHI",
					"Renderer"
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"ComputeFramework",
				}
			);

			if (Target.bBuildEditor)
			{
				PublicDependencyModuleNames.AddRange(
					new string[] {
						"MeshPartitionEditor",
					}
				);

				PrivateIncludePathModuleNames.AddRange([
					"UnrealEd",
				]);
			}
		}
	}
}
