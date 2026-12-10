// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
using UnrealBuildTool;

// Its only reflected type is a partial of a class in FoundationTestsPartialOwner
public class FoundationTestsPartialOnly : ModuleRules
{
	public FoundationTestsPartialOnly(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
				"FoundationTestsPartialOwner"
			});
	}
}
