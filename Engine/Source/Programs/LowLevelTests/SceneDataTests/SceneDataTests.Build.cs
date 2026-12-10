// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class SceneDataTests : TestModuleRules
{
	static SceneDataTests()
	{
		if (InTestMode)
		{
			TestMetadata = new Metadata
			{
				TestName = "SceneData",
				TestShortName = "SceneData",
				ReportType = "testdata"
			};
			TestMetadata.SupportedPlatforms.Add(UnrealTargetPlatform.Linux);
			TestMetadata.SupportedPlatforms.Add(UnrealTargetPlatform.Mac);
		}
	}

	public SceneDataTests(ReadOnlyTargetRules Target) : base(Target, true)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
				"RenderCore",
				"RHI",
			});
	}
}
