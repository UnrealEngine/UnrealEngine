// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[FileSetWatch("ShaderCacheCode", "**/*.h", "**/*.cpp", "Private/stb_preprocess/*.c")]
public class ShaderPreprocessor : ModuleRules
{
	public ShaderPreprocessor(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"RenderCore",
			}
		);

		PrivateDefinitions.Add("RAD_CONFIG=../StbConfig.h");

		// TODO: Disable SN-DBS distribution until ../StbConfig.h include from RAD_CONFIG can be resolved correctly
		bBuildLocallyWithSNDBS = true;
	}
}
