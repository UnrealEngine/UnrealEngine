// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class UAFAnimGenTests : TestModuleRules
{
	public UAFAnimGenTests(ReadOnlyTargetRules Target) : base(Target, true)
	{
		bAllowUETypesInNamespaces = true;

		PrivateIncludePaths.AddRange(
			// Any private include paths
			new string[] {
			}
		);

		PrivateDependencyModuleNames.AddRange(
			// Any private dependencies to link against
			new string[] {
				"Core",
				"CoreUObject",
				"Engine",
				"AnimDatabase",
				"Learning",
				"UAF",
				"UAFAnimNode",
				"UAFAnimGen"
			}
		);
	}
}
