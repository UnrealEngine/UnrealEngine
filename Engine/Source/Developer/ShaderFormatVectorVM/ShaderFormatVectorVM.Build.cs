// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.Desktop)]
[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
[FileSetWatch("ShaderCacheCode", "**/*.h", "**/*.cpp")]
public class ShaderFormatVectorVM : ModuleRules
{
	public ShaderFormatVectorVM(ReadOnlyTargetRules Target) : base(Target)
	{
		if (!Target.bBuildWithEditorOnlyData)
		{
			throw new BuildException($"Unable to instantiate {Name} module for non-editor-only-data targets.");
		}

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

		AddEngineThirdPartyPrivateStaticDependencies(Target, "HLSLCC");
		AddEngineThirdPartyPrivateStaticDependencies(Target, "ShaderConductor");

		if (Target.Platform == UnrealTargetPlatform.Mac || Target.Platform == UnrealTargetPlatform.Win64 || Target.Platform == UnrealTargetPlatform.Linux)
		{
			AddEngineThirdPartyPrivateStaticDependencies(Target, "ShaderConductorBinaries");
		}
	}
}
