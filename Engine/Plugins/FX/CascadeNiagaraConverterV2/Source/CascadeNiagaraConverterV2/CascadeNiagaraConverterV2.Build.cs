// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class CascadeNiagaraConverterV2 : ModuleRules
{
	public CascadeNiagaraConverterV2(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AnimationCore",
				"CascadeNiagaraConverterV2Runtime",
				"CascadeRuntime",
				"InputCore",
				"MessageLog",
				"MaterialEditor",
				"MeshDescription",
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
				"SkeletalMeshDescription",
				"Slate",
				"SlateCore",
				"SlateRHIRenderer",
				"StaticMeshDescription",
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
