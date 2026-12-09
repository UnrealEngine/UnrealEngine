// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.All)]
public class GlobalConfigurationDataTestsTarget : TestTargetRules
{
	public GlobalConfigurationDataTestsTarget(TargetInfo Target) : base(Target)
	{
		// Tests use USTRUCTs, so the UObject system must be initialized even when building this target directly
		bCompileAgainstCoreUObject = true;
	}
}
