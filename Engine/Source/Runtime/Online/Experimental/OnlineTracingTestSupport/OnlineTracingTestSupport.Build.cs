// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class OnlineTracingTestSupport : ModuleRules
{
	public OnlineTracingTestSupport(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"OnlineTracingInterface"
			});
	}
}
