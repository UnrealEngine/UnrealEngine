// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
		WindowsPlatform.ApplicationIcon = "Programs/UnrealBuildAccelerator/Source/Visualizer/Resources/Windows/UbaVisualizer.ico";
		if (ProjectFile != null)
		{
			FileReference ProjectIcon = FileReference.Combine(ProjectFile.Directory, "Source", "Visualizer", "Resources", "Windows", "UbaVisualizer.ico");
			if (FileReference.Exists(ProjectIcon))
			{
				WindowsPlatform.ApplicationIcon = ProjectIcon.FullName;
			}
		}

		if (Target.Platform == UnrealTargetPlatform.Linux)
		{
			bIsBuildingConsoleApplication = true;
		}

		// Program targets default to the DPI-unaware manifest and get bitmap-stretched on scaled displays
		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			string ManifestName = Target.Architectures.SingleArchitecture.bIsX64 ? "Default-Win64-dpiaware.manifest" : "Default-Win64-dpiaware-arm64.manifest";
			WindowsPlatform.ManifestFile = FileReference.Combine(Unreal.EngineDirectory, "Build", "Windows", "Resources", ManifestName).FullName;
		}
	}
}
