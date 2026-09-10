// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using UnrealBuildBase;
using UnrealBuildTool;

public class UbaVisualizerTarget : TargetRules
{
	public UbaVisualizerTarget(TargetInfo Target) : base(Target)
	{
		LaunchModuleName = "UbaVisualizer";
		UbaAgentTarget.CommonUbaSettings(this, Target);
		bIsBuildingConsoleApplication = false;
		WindowsPlatform.ApplicationIcon = "Programs/UnrealBuildAccelerator/Visualizer/Resources/Windows/UbaVisualizer.ico";

		if (Target.Platform == UnrealTargetPlatform.Linux)
		{
			bIsBuildingConsoleApplication = true;
			AdditionalLinkerArguments += " -Wl,--allow-shlib-undefined"; // System graphics DSOs are link inputs, not bundled runtime libraries. Their transitive dependencies are supplied by the target Linux distro.
		}

		// Program targets default to the DPI-unaware manifest and get bitmap-stretched on scaled displays
		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			string ManifestName = Target.Architectures.SingleArchitecture.bIsX64 ? "Default-Win64-dpiaware.manifest" : "Default-Win64-dpiaware-arm64.manifest";
			WindowsPlatform.ManifestFile = FileReference.Combine(Unreal.EngineDirectory, "Build", "Windows", "Resources", ManifestName).FullName;
		}
	}
}
