// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[FileSetWatch("ShaderCacheCode", "**/*.h", "**/*.cpp")]
public class ShaderFormatVectorVM : ModuleRules
{
	public ShaderFormatVectorVM(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateIncludePathModuleNames.AddRange(
			new string[] {
				"TargetPlatform",
				}
			);

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"RenderCore",
				"ShaderBuild",
				"ShaderCompilerCommon",
				"ShaderPreprocessor",
				"VectorVM",
				}
			);

		AddEngineThirdPartyPrivateStaticDependencies(Target,
			"HLSLCC"
			);
	}
}
