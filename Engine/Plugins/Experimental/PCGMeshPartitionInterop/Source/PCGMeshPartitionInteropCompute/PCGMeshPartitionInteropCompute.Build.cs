// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;

namespace UnrealBuildTool.Rules
{
	public class PCGMeshPartitionInteropCompute : ModuleRules
	{
		public PCGMeshPartitionInteropCompute(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Projects",
					"RHI",
					"RenderCore",
					"Renderer",
				});

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Engine",
				});

			PrivateIncludePaths.AddRange(
				new string[] {
					Path.Combine(GetModuleDirectory("Renderer"), "Private"),
				});
		}
	}
}
