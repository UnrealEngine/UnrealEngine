// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool.Rules
{
	// The render mesh description setup that the static mesh builder and Landscape share. It doesn't link Engine: the static
	// mesh and its build settings are in RenderAssets.
	public class MeshBuilderCommon : ModuleRules
	{
		public MeshBuilderCommon(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
			[
				"Core",
				"RenderAssets", // UStaticMesh, FMeshBuildSettings, the vertex buffers in ThirdPartyBuildOptimizationHelper.h
			]);

			PrivateDependencyModuleNames.AddRange(
			[
				"CoreUObject",
				"MeshDescription",
				"StaticMeshDescription",
				"MeshUtilitiesCommon",
				"RenderCore", // RenderUtils.h
			]);

			AddEngineThirdPartyPrivateStaticDependencies(Target,
				"nvTessLib"
				);
		}
	}
}
