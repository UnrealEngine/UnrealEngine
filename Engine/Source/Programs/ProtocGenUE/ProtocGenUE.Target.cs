// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;
using System.Collections.Generic;

[SupportedPlatforms(UnrealPlatformClass.All)]
public class ProtocGenUETarget : TargetRules
{
	public ProtocGenUETarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Program;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		LinkType = TargetLinkType.Monolithic;
		LaunchModuleName = "ProtocGenUE";

		// Lean and mean
		bBuildDeveloperTools = false;

		// This is a protoc plugin command-line tool; it does not need editor-only data.
		bBuildWithEditorOnlyData = false;

		// Not linking against the engine; compile out references from Core to the rest of the engine.
		bCompileAgainstEngine = false;
		bCompileAgainstCoreUObject = false;
		bCompileAgainstApplicationCore = false;
		bCompileICU = false;

		// Standalone protoc plugin, also shipped prebuilt in Engine/Binaries/ThirdParty/ProtocGenUE.
		// Don't link Intel TBB so the executable has no tbb12.dll/tbbmalloc.dll runtime dependency.
		bUsesIntelTBB = false;

		// The protobuf compiler library (libprotoc) relies on C++ exceptions in some code paths.
		bForceEnableExceptions = true;

		// protoc plugins communicate over stdin/stdout: this is a console application (main()), not WinMain().
		bIsBuildingConsoleApplication = true;
	}
}
