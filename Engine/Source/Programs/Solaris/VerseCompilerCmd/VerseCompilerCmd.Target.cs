// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class VerseCompilerCmdTarget : TargetRules
{
	public VerseCompilerCmdTarget(TargetInfo Target) : base(Target)
	{
		bUsesIntelTBB = false;
		GlobalDefinitions.Add("UE_EXTERNAL_PROFILING_ENABLED=0");

		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;

		Type = TargetType.Program;
		LinkType = TargetLinkType.Monolithic;
		bWarningsAsErrors = true;

		bLegalToDistributeBinary = true;

        SolutionDirectory = "Verse";
		LaunchModuleName = "VerseCompilerCmd";

        // Lean and mean
        bBuildDeveloperTools = false;
        // Nor editor-only data
        bBuildWithEditorOnlyData = false;

        // Currently this module is not linking against the engine, so we'll compile out references from Core to the rest of the engine
        bCompileAgainstEngine = false;
        bCompileAgainstCoreUObject = false;

        // This module has no exports, so no need to verify that a .lib and .exp file was emitted by the linker.
        bHasExports = false;

        // This is a console application, not a Windows app (sets entry point to main(), instead of WinMain())
        bIsBuildingConsoleApplication = true;
	}
}
