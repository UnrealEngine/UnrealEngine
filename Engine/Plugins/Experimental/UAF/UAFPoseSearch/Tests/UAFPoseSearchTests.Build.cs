// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;
using UnrealBuildTool;

public class UAFPoseSearchTests : TestModuleRules
{
	public UAFPoseSearchTests(ReadOnlyTargetRules Target) : base(Target, true)
	{
		bAllowUETypesInNamespaces = true;
		
		PrivateIncludePaths.AddRange(
			// Any private include paths
			new string[] {
				Path.Combine(GetModuleDirectory("UAFPoseSearch"), "Private"),
				Path.Combine(GetModuleDirectory("UAFAnimNode"), "..", "..", "Tests", "Private"),
			}
		);
		
		PrivateDependencyModuleNames.AddRange(
			// Any private dependencies to link against
			new string[] {
				"Core",
				"CoreUObject",
				"Engine",
				"RigVM",
				"UAF",
				"UAFAnimGraph",
				"UAFAnimNode",
				"UAFPoseSearch"
			}
		);
	}
}