// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

		// The coordinator's tested code is header-only, so the module is not linked
		string CoordinatorPath = Path.Combine(EngineDirectory, "Source", "Developer", "UbaCoordinatorHorde");
		PrivateIncludePaths.Add(Path.Combine(CoordinatorPath, "Private"));
		PrivateIncludePaths.Add(Path.Combine(CoordinatorPath, "Public"));
		PrivateIncludePaths.Add(Path.Combine(EngineDirectory, "Source", "Programs", "UnrealBuildAccelerator", "Source", "Core", "Public"));
	}
}
