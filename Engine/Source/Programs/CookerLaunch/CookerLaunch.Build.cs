// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatformGroups("Desktop")]
public class CookerLaunch : ModuleRules
{
	public CookerLaunch(ReadOnlyTargetRules Target) : base(Target)
	{
		bTreatAsEngineModule = true;

		PrivateDependencyModuleNames.AddRange([
			"ApplicationCore",
			"Cooker",
			"Core",
			"CoreUObject",
			"DerivedDataCache",
			"MainLoop",
			"Projects",
			"TargetPlatform",
		]);

		// The host target platform the cooker can cook for.
		if (Target.Platform.IsInGroup(UnrealPlatformGroup.Windows))
		{
			PrivateDependencyModuleNames.Add("WindowsTargetPlatform");
		}
		else if (Target.Platform == UnrealTargetPlatform.Mac)
		{
			PrivateDependencyModuleNames.Add("MacTargetPlatform");
		}
		else if (Target.Platform == UnrealTargetPlatform.Linux)
		{
			PrivateDependencyModuleNames.Add("LinuxTargetPlatform");
		}
		else if (Target.Platform == UnrealTargetPlatform.LinuxArm64)
		{
			PrivateDependencyModuleNames.AddRange([
				"LinuxArm64TargetPlatform",
				"LinuxArm64TargetPlatformControls",
				"LinuxArm64TargetPlatformSettings",
			]);
		}
	}
}
