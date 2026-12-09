// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
