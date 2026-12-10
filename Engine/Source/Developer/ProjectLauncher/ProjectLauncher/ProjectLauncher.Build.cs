// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class ProjectLauncher : ModuleRules
{
	public ProjectLauncher(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
		[
			"Core",
			"CoreUObject",
			"TargetPlatform",
			"DesktopPlatform",
			"ApplicationCore",
			"InputCore",
			"WorkspaceMenuStructure",
			"ToolWidgets",
			"TargetDeviceServices",
			"Projects",
			"DeveloperToolSettings",
			"Zen",
			"Json",
		]);

		PublicDependencyModuleNames.AddRange(
		[
			"Slate",
			"SlateCore",
			"LauncherServices",
		]);

		// loaded at the end of module startup, so the extensions are available wherever the launcher is
		DynamicallyLoadedModuleNames.Add("CommonLaunchExtensions");

		// the internal extensions module only exists in Restricted source trees; test targets link
		// everything into one unrestricted binary, which may not reference a restricted module
		if (!Target.IsTestTarget && System.IO.Directory.Exists(System.IO.Path.Combine(EngineDirectory, "Restricted", "NotForLicensees", "Source", "Developer", "ProjectLauncher", "InternalLaunchExtensions")))
		{
			DynamicallyLoadedModuleNames.Add("InternalLaunchExtensions");
		}

		RuntimeDependencies.Add("$(EngineDir)/Source/Developer/ProjectLauncher/Resources/*");

		if (Target.bCompileAgainstEditor)
		{
			PrivateDependencyModuleNames.AddRange(
			[
				"Engine",
				"AssetRegistry",
			]);
		}
	}
}
