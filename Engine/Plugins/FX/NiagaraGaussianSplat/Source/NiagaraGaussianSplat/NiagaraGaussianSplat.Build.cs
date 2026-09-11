// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class NiagaraGaussianSplat : ModuleRules
	{
		public NiagaraGaussianSplat(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

			PublicDependencyModuleNames.AddRange(new[] { "Core" });

			PrivateDependencyModuleNames.AddRange(
				new[]
				{
					"CoreUObject",
					"DeveloperSettings",
					"Engine",
					"Renderer",
					"Slate",
					"SlateCore",
					"Projects",

					// Renderer plugin (asset, component, render resource, view extension)
					"GaussianSplat",
					"GaussianSplatShader",
					"GaussianSplatSceneViewExtension",

					// Data interface dependencies
					"Niagara",
					"NiagaraCore",
					"VectorVM",
					"RenderCore",
					"RHI"
				}
			);

			if (Target.bBuildEditor == true)
			{
				PrivateDependencyModuleNames.AddRange(
					new[]
					{
						"DerivedDataCache",
						"UnrealEd"
					}
				);
			}
		}
	}
}
