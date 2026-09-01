// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.Desktop)]
public class UbaVisualizer2Target : TargetRules
{
	public UbaVisualizer2Target(TargetInfo Target) : base(Target)
	{
		LaunchModuleName = "UbaVisualizer2";
		UbaAgentTarget.CommonUbaSettings(this, Target);
		bIsBuildingConsoleApplication = false;
		WindowsPlatform.ApplicationIcon = "Programs/UnrealBuildAccelerator/Visualizer2/Resources/Windows/UbaVisualizer.ico";
		if (Target.Platform == UnrealTargetPlatform.Mac)
		{
			OutputFile = null;
			ExeBinariesSubFolder = "UnrealBuildAccelerator";
		}
	}
}
