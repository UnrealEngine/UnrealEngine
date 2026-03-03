// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class MovieRenderPipelineTmvEncoder : ModuleRules
	{
		public MovieRenderPipelineTmvEncoder(ReadOnlyTargetRules Target) : base(Target)
		{
            PublicDependencyModuleNames.AddRange(				
				new string[] {
					"MovieRenderPipelineCore",
					"MovieRenderPipelineSettings",
					"OpenColorIO",
					"SlateCore",
                });

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
                    "CoreUObject",
                    "Engine",
                    "ImageCore",
                    "RHI",
                    "TmvMedia",
                }
            );
        }
    }
}
