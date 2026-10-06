// Copyright Epic Games, Inc. All Rights Reserved.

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

		// the internal extensions module only exists in Restricted source trees
		if (System.IO.Directory.Exists(System.IO.Path.Combine(EngineDirectory, "Restricted", "NotForLicensees", "Source", "Developer", "ProjectLauncher", "InternalLaunchExtensions")))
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
