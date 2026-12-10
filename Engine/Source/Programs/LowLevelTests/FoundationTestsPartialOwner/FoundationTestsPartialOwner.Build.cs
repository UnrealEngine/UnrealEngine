// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
using UnrealBuildTool;

// Owns the classes that FoundationTests extends with partials from another module
public class FoundationTestsPartialOwner : ModuleRules
{
	public FoundationTestsPartialOwner(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject"
			});
	}
}
