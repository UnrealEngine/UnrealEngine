// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class CascadeNiagaraConverterV2Shader : ModuleRules
{
	public CascadeNiagaraConverterV2Shader(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"Projects",
				"RenderCore",
			}
		);
	}
}
