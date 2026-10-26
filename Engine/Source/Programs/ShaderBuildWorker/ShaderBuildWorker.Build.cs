// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.Desktop)]
public abstract class ShaderBuildWorkerTargetBase : DerivedDataBuildWorkerTarget
{
	public ShaderBuildWorkerTargetBase(TargetInfo Target) : base(Target)
	{
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;

		SolutionDirectory += "/Shader";
		LaunchModuleName = "ShaderBuildWorker";

		bCompileAgainstApplicationCore = true;

		if (bShaderCompilerWorkerTrace)
		{
			GlobalDefinitions.Add("LLM_ENABLED_IN_CONFIG=1");
			GlobalDefinitions.Add("UE_MEMORY_TAGS_TRACE_ENABLED=1");
			bEnableTrace = true;
		}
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
