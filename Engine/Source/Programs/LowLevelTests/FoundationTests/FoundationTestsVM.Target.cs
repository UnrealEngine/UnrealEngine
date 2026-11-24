// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.All)]
public class FoundationTestsVMTarget : FoundationTestsTarget
{
	public FoundationTestsVMTarget(TargetInfo Target) : base(Target)
	{
		// Point us back at the real module.
		LaunchModuleName = "FoundationTests";

		//Force NewVM target.
		bUseVerseBPVM = false;

		// Project file generation would otherwise add AutoRTFM to every module, including Catch2, which AutoRTFM itself depends on.
		if (!bGenerateProjectFiles)
		{
			bUseAutoRTFMCompiler = true;
		}
	}
}
