// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;
using UnrealBuildTool;

public class UbaCoordinatorHordeTests : TestModuleRules
{
	public UbaCoordinatorHordeTests(ReadOnlyTargetRules Target) : base(Target, true)
	{
		TestMetadata = new Metadata()
		{
			TestName = "UbaCoordinatorHorde",
			TestShortName = "UbaCoordinatorHorde",
			ReportType = "xml",
			SupportedPlatforms = { UnrealTargetPlatform.Win64, UnrealTargetPlatform.Linux, UnrealTargetPlatform.Mac }
		};

		PrivateDependencyModuleNames.AddRange(new string[] { "Core", "Json" });

		// The coordinator's server-independent HTTP and agent handling is header-only, so the module itself is not linked
		PrivateIncludePaths.Add(Path.Combine(EngineDirectory, "Source", "Developer", "UbaCoordinatorHorde", "Private"));
	}
}
