// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms("Win64", "Mac", "Linux")]
public class MoverUnitTests : TestModuleRules
{
	static MoverUnitTests()
	{
		if (InTestMode)
		{
			TestMetadata = new Metadata();
			TestMetadata.TestName = "MoverPlugin";
			TestMetadata.TestShortName = "Mover";
			TestMetadata.SupportedPlatforms.Add(UnrealTargetPlatform.Mac);
			TestMetadata.SupportedPlatforms.Add(UnrealTargetPlatform.Linux);
		}
	}

	public MoverUnitTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Mover",
				"ChaosMover",
			}
		);

		// The tests reach systems that are private to the ChaosMover plugin
		PrivateIncludePaths.Add(System.IO.Path.Combine(EngineDirectory, "Plugins/Experimental/ChaosMover/Source/ChaosMover/Private"));
	}
}
