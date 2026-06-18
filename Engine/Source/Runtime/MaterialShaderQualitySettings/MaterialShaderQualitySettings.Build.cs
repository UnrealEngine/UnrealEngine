// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MaterialShaderQualitySettings : ModuleRules
{
	public MaterialShaderQualitySettings(ReadOnlyTargetRules Target) : base(Target)
	{
		ShortName = "MSQS";

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"RHI",
			}
		);
	}
}
