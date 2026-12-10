// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
