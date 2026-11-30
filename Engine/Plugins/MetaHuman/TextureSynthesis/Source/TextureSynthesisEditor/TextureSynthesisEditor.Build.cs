// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class TextureSynthesisEditor : ModuleRules
{
	public TextureSynthesisEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"TextureSynthesis"
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"AssetRegistry",
			"CoreUObject",
			"Engine",
			"ImageCore",
			"Json",
			"Projects",
			"RenderCore",
			"RHI",
			"TextureSynthesisCore",
			"TextureSynthesisShaders"
		});
	}
}
