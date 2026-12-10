// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.All)]
public class ProtoCoreTestsTarget : TestTargetRules
{
	public ProtoCoreTestsTarget(TargetInfo Target) : base(Target)
	{
		// ProtoCore is a pure runtime module; no engine, CoreUObject, ApplicationCore
		// or Slate needed. (Wire compatibility is checked against golden byte vectors,
		// so there is no libprotobuf/abseil dependency here.)
		if (Target.Platform == UnrealTargetPlatform.IOS)
		{
			// iOS: the LowLevelTestsRunner no-ApplicationCore stub (Platform/IOS/MissingModuleSymbols.cpp) does not
			// compile (NSObject undeclared), so iOS test targets need ApplicationCore, as FoundationTests/WebTests use.
			// ApplicationCore pulls in CoreUObject, so leave bCompileAgainstCoreUObject to UBT TestMode's dependency
			// scan: forcing it false here resets the flag on every re-analysis and TestMode recurses until it aborts.
			bCompileAgainstApplicationCore = true;
		}
		else
		{
			bCompileAgainstCoreUObject = false;
			bCompileAgainstApplicationCore = false;
		}

		// The Catch2 low-level test framework uses C++ exceptions for assertion flow.
		bForceEnableExceptions = true;

		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
	}
}
