// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using UnrealBuildTool;

public class AutoRTFMTests : ModuleRules
{
	public AutoRTFMTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"AutoRTFM",
				"Catch2Extras",
				"Core",
				"CoreUObject",
				"MainLoop",
				"ApplicationCore",
				"Projects",
			}
		);

		if (Target.bBuildWithEditorOnlyData)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[] { "DesktopPlatform" }
			);
		}

		// When a target builds editor code (`AutoRTFMTestsWithEditor`), the asset registry's build
		// rules dynamically load `DirectoryWatcher` and `TargetPlatform`, and the latter drags in a
		// huge tree of Slate/RHI/editor modules that cannot compile in this program's
		// WITH_EDITOR-without-WITH_ENGINE configuration. So we only test against the asset registry
		// in the non-editor variants of this target.
		if (!Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.Add("AssetRegistry");
			PrivateDefinitions.Add("AUTORTFMTESTS_WITH_ASSETREGISTRY=1");
		}
		else
		{
			PrivateDefinitions.Add("AUTORTFMTESTS_WITH_ASSETREGISTRY=0");
		}

		// CoverageCounterRollback.cpp reads the coverage runtime's counters, which only a
		// -CodeCoverage build links.
		PrivateDefinitions.Add($"AUTORTFMTESTS_WITH_CODE_COVERAGE={(Target.bCodeCoverage ? 1 : 0)}");

		PrivateIncludePaths.AddRange(
			new string[]
			{
				Path.Combine(GetModuleDirectory("AutoRTFM"), "Private"),
				Path.Combine(GetModuleDirectory("Core"), "Private"),
				Path.Combine(GetModuleDirectory("CoreUObject"), "Internal"),
			});

		// Loaded only by name, so that tests can unload it and load it again.
		DynamicallyLoadedModuleNames.Add("AutoRTFMTestsReloadable");
		PrivateIncludePathModuleNames.Add("AutoRTFMTestsReloadable");

		PCHUsage = PCHUsageMode.NoPCHs;
		FPSemantics = FPSemanticsMode.Precise;
	}
}
