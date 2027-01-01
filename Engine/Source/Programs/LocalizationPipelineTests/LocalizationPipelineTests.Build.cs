// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class LocalizationPipelineTests : TestModuleRules
{
	static LocalizationPipelineTests()
	{
		if (InTestMode)
		{
			TestMetadata = new Metadata
			{
				TestName = "LocalizationPipeline",
				TestShortName = "LocalizationPipeline",
				ReportType = "testdata"
			};
			TestMetadata.SupportedPlatforms.Add(UnrealTargetPlatform.Linux);
			TestMetadata.SupportedPlatforms.Add(UnrealTargetPlatform.Mac);

			TestMetadata.ModularLinkingPlatforms.Add(UnrealTargetPlatform.Win64);
		}
	}

	public LocalizationPipelineTests(ReadOnlyTargetRules Target) : base(Target, true)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
				"HTTP",
				"Localization",
				"Projects",
				"LocalizationPipeline",
				"SourceControl"
			});

		// Most of the pipeline is private: only what the editor commandlets and a job host need is public, and the
		// rest should not become API nobody asked for. Tests ship with the module, so they are allowed to see it.
		PrivateIncludePaths.Add("Developer/LocalizationPipeline/Private");
	}
}
