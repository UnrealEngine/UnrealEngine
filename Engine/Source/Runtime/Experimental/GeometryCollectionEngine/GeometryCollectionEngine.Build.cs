// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Generic;

namespace UnrealBuildTool.Rules
{
	public class GeometryCollectionEngine : ModuleRules
	{
        public GeometryCollectionEngine(ReadOnlyTargetRules Target) : base(Target)
		{
			SetupModulePhysicsSupport(Target);
			SetupIrisSupport(Target);

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"ChaosSolverEngine",
					"Core",
					"CoreUObject",
					"DataflowCore",
					"DataflowEngine",
					"Engine",
					"FieldSystemEngine",
					"IntelISPC",
					"ISMPool",
					"MeshDescription",
					"NetCore",
					"RenderCore",
					"RHI",
					"SkeletalMeshDescription",
					"StaticMeshDescription",
				}
				);

			// Avoid pulling in Renderer module into the server builds.
			if (Target.Type != TargetType.Server)
			{
				PublicDependencyModuleNames.Add("Renderer");

				// For the scene extension.
				PrivateIncludePaths.Add(System.IO.Path.Combine(GetModuleDirectory("Renderer"), "Private"));
			}

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"MeshConversion",
					"GeometryCore",
					"PhysicsCore",
				}
				);

			if (Target.bBuildEditor)
            {
				DynamicallyLoadedModuleNames.Add("NaniteBuilder");
				PrivateIncludePathModuleNames.Add("NaniteBuilder");
				PrivateIncludePathModuleNames.AddRange([
					"MeshUtilities",
				]);

				PublicDependencyModuleNames.Add("EditorFramework");

				PrivateDependencyModuleNames.Add("SkeletalMeshUtilitiesCommon");
				PrivateDependencyModuleNames.Add("DerivedDataCache");
			}

			PrivateDefinitions.Add("CHAOS_INCLUDE_LEVEL_1=1");
		}
	}
}
