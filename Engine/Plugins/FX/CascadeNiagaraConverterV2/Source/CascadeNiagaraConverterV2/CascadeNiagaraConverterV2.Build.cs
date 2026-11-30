// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class CascadeNiagaraConverterV2 : ModuleRules
{
	public CascadeNiagaraConverterV2(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"CascadeNiagaraConverterV2Runtime",
				"CascadeRuntime",
				"InputCore",
				"MessageLog",
				"MaterialEditor",
				"AssetTools",
				"UnrealEd",
				"ContentBrowser",
				"ToolMenus",
				"ApplicationCore",
				"ImageCore",
				"ImageWrapper",
				"Json",
				"PropertyEditor",
				"RenderCore",
				"RHI",
				"Slate",
				"SlateCore",
				"SlateRHIRenderer",
			}
		);

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"NiagaraCore",
				"Niagara",
				"NiagaraEditor",
				"AssetRegistry",
				"Slate",
				"SlateCore",
			}
		);
	}
}
