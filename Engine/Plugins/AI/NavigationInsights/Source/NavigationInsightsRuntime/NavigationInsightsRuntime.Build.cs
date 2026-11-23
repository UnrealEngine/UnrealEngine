// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class NavigationInsightsRuntime : ModuleRules
{
	public NavigationInsightsRuntime(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupModuleTraceBasedDebuggersSupport(Target);
		PrivateDefinitions.Add("WITH_NAVIGATION_INSIGHTS_REWIND=" + (Target.bCompileRewindDebuggerSupport ? "1" : "0"));
		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core", "CoreUObject", "Engine", "NavigationSystem"
		});
		PrivateDependencyModuleNames.AddRange(new string[] { "CoreOnline", "Entity", "MassCore", "MassEntity", "RewindDebuggerRuntimeInterface", "TraceLog" });
		if (Target.bCompileRewindDebuggerSupport)
		{
			PrivateDependencyModuleNames.AddRange(new string[] { "TraceBasedDebuggers", "Messaging", "RewindDebuggerRuntime" });
		}
		if (Target.bCompileRecast)
		{
			PrivateDependencyModuleNames.Add("Navmesh");
		}
	}
}
