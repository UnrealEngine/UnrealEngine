// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;

namespace UnrealBuildTool.Rules
{
	public class NiagaraLightweight : ModuleRules
	{
		public NiagaraLightweight(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

			PublicDependencyModuleNames.AddRange(
				new[]
				{
					"Core",
					"RenderCore",
					"RHI",
					"Projects",
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new[]
				{
					"CoreUObject",
					"Engine",
					"Renderer",

					"ComputeFramework",
					"Niagara",
					"NiagaraCore",
					"NiagaraShader",
					"VectorVM",
				}
			);

			// The asset-backed template compiles its kernel through ComputeFramework's private FComputeKernelResource.
			PrivateIncludePaths.Add(Path.Combine(GetModuleDirectory("ComputeFramework"), "Private"));

			if (Target.bBuildEditor == true)
			{
				PrivateDependencyModuleNames.Add("UnrealEd");
			}
		}
	}
}
