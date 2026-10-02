// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class UAFStateTreeTests : TestModuleRules
{
	public UAFStateTreeTests(ReadOnlyTargetRules Target) : base(Target, true)
	{
		bAllowUETypesInNamespaces = true;
		
		PrivateIncludePaths.AddRange(
			new string[] {
				System.IO.Path.Combine(PluginDirectory, "Source/UAFStateTree/Private"),
			}
		);
		
		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"UAF",
				"UAFAnimGraph",
				"UAFAnimNode",
				"UAFStateTree",
				"StateTreeModule"
			}
		);
	}
}