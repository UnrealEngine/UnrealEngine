// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class NavigationRewindDebugger : ModuleRules
{
	public NavigationRewindDebugger(ReadOnlyTargetRules Target) : base(Target)
	{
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
