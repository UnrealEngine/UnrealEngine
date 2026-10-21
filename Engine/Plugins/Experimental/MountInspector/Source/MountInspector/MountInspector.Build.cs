// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MountInspector : ModuleRules
{
	public MountInspector(ReadOnlyTargetRules Target) : base(Target)
	{
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"InstallBundleManager",
			}
		);
	}
}
