// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class NavigationRewindDebugger : ModuleRules
{
	public NavigationRewindDebugger(ReadOnlyTargetRules Target) : base(Target)
	{
		// This module enables AutoRTFM for callbacks bound to FDebugDrawDelegate.
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"ApplicationCore", "AsyncFunctionResult", "Core", "CoreUObject", "DeveloperSettings", "EditorViewport", "Engine", "GameplayInsights", "InputCore", "LevelEditor", "Messaging", "MessagingCommon", "NavigationInsightsRuntime", "NavigationSystem",
			"Navmesh", "RenderCore", "RewindDebuggerInterface", "RewindDebuggerRuntime", "SceneOutliner", "SessionServices", "Slate", "SlateCore", "NetCore",
			"ToolMenus", "ToolsetCore", "ToolsetRegistry", "ToolWidgets", "TraceAnalysis", "TraceBasedDebuggers", "TraceLog", "TraceServices", "TypedElementFramework",
			"TypedElementRuntime", "UnrealEd", "Settings"
		});
		SetupIrisSupport(Target);
	}
}
