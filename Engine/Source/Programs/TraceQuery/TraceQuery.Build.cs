// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class TraceQuery : ModuleRules
{
	public TraceQuery(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicIncludePathModuleNames.Add("Launch");
		PrivateDependencyModuleNames.Add("Core");
		PrivateDependencyModuleNames.Add("Projects");
		PrivateDependencyModuleNames.Add("TraceAnalysis");
		PrivateDependencyModuleNames.Add("TraceServices");
	}
}
