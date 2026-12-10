// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class EditorSysConfigAssistant : ModuleRules
{
	public EditorSysConfigAssistant(ReadOnlyTargetRules Target) : base(Target)
	{
		// Callbacks bound to the IModularFeatures registration and unregistration events require AutoRTFM instrumentation.
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"InputCore",
				"InteractiveToolsFramework",
				"UnrealEd",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Analytics",
				"AnalyticsET",
				"CoreUObject",
				"Documentation",
				"EditorSubsystem",
				"Engine",
				"MainFrame",
				"Projects",
				"RHI",
				"Slate",
				"SlateCore",
				"ToolWidgets",
				"TypedElementFramework",
			}
		);
	}
}
