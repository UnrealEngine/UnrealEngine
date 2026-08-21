// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class UAFControlRigTests : TestModuleRules
{
	public UAFControlRigTests(ReadOnlyTargetRules Target) : base(Target, true)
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
				"AnimationCore",
				"ControlRig",
				"Core",
				"CoreUObject",
				"Engine",
				"UAF",
				"UAFAnimNode",
				"UAFControlRig"
			}
		);
	}
}