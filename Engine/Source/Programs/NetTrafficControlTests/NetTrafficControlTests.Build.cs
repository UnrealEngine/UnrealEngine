// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

[SupportedPlatforms("Win64", "Linux")]
public class NetTrafficControlTests : TestModuleRules
{
	static NetTrafficControlTests()
	{
		if (InTestMode)
		{
			TestMetadata = new Metadata();
			TestMetadata.TestName = "NetTrafficControl";
			TestMetadata.TestShortName = "Net Traffic Control";
			TestMetadata.SupportedPlatforms.Add(UnrealTargetPlatform.Win64);
			TestMetadata.SupportedPlatforms.Add(UnrealTargetPlatform.Linux);
		}
	}

	public NetTrafficControlTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"NetCore",
			}
		);
	}
}
