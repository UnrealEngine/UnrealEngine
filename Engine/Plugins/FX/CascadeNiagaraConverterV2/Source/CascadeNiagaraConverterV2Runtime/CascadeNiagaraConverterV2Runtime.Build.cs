// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class CascadeNiagaraConverterV2Runtime : ModuleRules
{
	public CascadeNiagaraConverterV2Runtime(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"Niagara",
				"NiagaraCore",
				"NiagaraShader",
				"RenderCore",
				"RHI",
				"VectorVM",
			}
		);
	}
}
