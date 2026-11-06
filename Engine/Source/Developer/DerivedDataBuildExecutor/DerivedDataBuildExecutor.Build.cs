// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.Desktop)]
[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
public class DerivedDataBuildExecutor : ModuleRules
{
	public DerivedDataBuildExecutor(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"DerivedDataCache",
			"DesktopPlatform",
			"Json",
			"TraceLog",
			"Zen",
		});
	}
}
