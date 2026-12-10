// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class CrashDiagnostics : ModuleRules
{
	public CrashDiagnostics(ReadOnlyTargetRules Target) : base(Target)
	{
		// Callbacks bound to the IModularFeatures registration and unregistration events require AutoRTFM instrumentation.
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateIncludePathModuleNames.AddRange(
			new string[]
			{
				"EditorPerformance",
				"Settings",
			}
		);

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"TypedElementFramework",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"ApplicationCore",
				"CoreUObject",
				"CrashReportCore",
				"EditorFramework",
				"HTTP",
				"InputCore",
				"Json",
				"JsonUtilities",
				"Slate",
				"SlateCore",
				"TedsQueryStack",
				"TedsTableViewer",
				"ToolMenus",
				"ToolWidgets",
				"UnrealEd",
				"XmlParser",
			}
		);
	}
}