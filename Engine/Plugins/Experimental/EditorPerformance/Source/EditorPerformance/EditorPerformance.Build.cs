// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class EditorPerformance : ModuleRules
{
	public EditorPerformance(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"ApplicationCore",
				"Core",
				"CoreUObject",
				"CrashDiagnostics",
				"DerivedDataCache",
				"EditorFramework",
				"EditorSubsystem",
				"EditorSysConfigAssistant",
				"EditorWidgets",
				"Engine",
				"InputCore",
				"MainFrame",
				"MessageLog",
				"OutputLog",
				"Slate",
				"SlateCore",
				"StallLogSubsystem",
				"StudioTelemetry",
				"ToolMenus",
				"ToolWidgets",
				"TypedElementFramework",
				"UnrealEd",
				"Virtualization",
				"WorkspaceMenuStructure",
			});

		PrivateIncludePathModuleNames.AddRange
		(
			new string[]
			{
				"Settings",
				"WorkspaceMenuStructure",
			}
		);

		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;

		// This module needs AutoRTFM so disable the auto-disable since its in an editor-only plugin.
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;
	}
}
