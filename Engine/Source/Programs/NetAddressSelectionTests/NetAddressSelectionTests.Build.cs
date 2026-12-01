// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms("Win64", "Linux")]
public class NetAddressSelectionTests : TestModuleRules
{
	static NetAddressSelectionTests()
	{
		if (InTestMode)
		{
			TestMetadata = new Metadata();
			TestMetadata.TestName = "NetAddressSelection";
			TestMetadata.TestShortName = "Net Address Selection";
			TestMetadata.SupportedPlatforms.Add(UnrealTargetPlatform.Win64);
			TestMetadata.SupportedPlatforms.Add(UnrealTargetPlatform.Linux);
		}
	}

	public NetAddressSelectionTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"Icmp",
				"NetCore",
				"OnlineBase",
				"Sockets",
			}
		);
	}
}
