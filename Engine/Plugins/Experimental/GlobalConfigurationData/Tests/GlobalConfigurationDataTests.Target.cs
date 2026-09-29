// Copyright Epic Games, Inc. All Rights Reserved.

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
