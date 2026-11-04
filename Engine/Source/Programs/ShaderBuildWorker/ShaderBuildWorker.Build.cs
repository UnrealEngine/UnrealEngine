// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.Desktop)]
public abstract class ShaderBuildWorkerTargetBase : DerivedDataBuildWorkerTarget
{
	public ShaderBuildWorkerTargetBase(TargetInfo Target) : base(Target)
	{
		SolutionDirectory += "/Shader";
		LaunchModuleName = "ShaderBuildWorker";
	}
}

public class ShaderBuildWorker : ModuleRules
{
	public ShaderBuildWorker(ReadOnlyTargetRules Target) : base(Target)
	{
		bTreatAsEngineModule = true;

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"DerivedDataBuildWorker",
			});

		DynamicallyLoadedModuleNames.AddRange(
			new string[] {
				"ShaderBuild",
				"ShaderPreprocessor",
			});
	}
}
