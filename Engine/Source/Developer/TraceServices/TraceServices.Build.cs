// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class TraceServices : ModuleRules
{
	public TraceServices(ReadOnlyTargetRules Target) : base(Target)
	{
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;

		// The ZenLog analyzer uses libfmt to render fmt-style log messages.
		// Use fmt in header-only mode rather than linking the prebuilt
		// ThirdParty/fmt library: that lib is built with static CRT
		// (bUseStaticCRT=true, see Programs/Unsync/Unsync.Target.cs), which
		// conflicts with the dynamic-CRT editor/Insights targets that link
		// TraceServices. Header-only also sidesteps fmt's prebuilt-lib
		// expectations about exceptions: TraceServices builds with the
		// target's default exception setting (off under UnrealInsights),
		// and fmt auto-detects that and routes format errors through
		// FMT_ASSERT. We rely on zen-emitted templates being well-formed.
		//
		// Both the include path and FMT_HEADER_ONLY must stay private: fmt
		// is only consumed by ZenLogTraceAnalysis.cpp. Exposing the include
		// path publicly without also exposing FMT_HEADER_ONLY would let
		// dependent modules pull in fmt headers in non-header-only mode and
		// generate references to the prebuilt static-CRT lib.
		PrivateDefinitions.Add("FMT_HEADER_ONLY=1");
		PrivateIncludePaths.Add(Path.Combine(EngineDirectory, "Source", "ThirdParty", "fmt", "8.1.1", "include"));

		PublicDependencyModuleNames.AddRange(
			new string[] {
				"Cbor",
				"Core",
				"CoreUObject",
				"SymsLib",
				"TraceAnalysis",
			}
		);
	}
}
