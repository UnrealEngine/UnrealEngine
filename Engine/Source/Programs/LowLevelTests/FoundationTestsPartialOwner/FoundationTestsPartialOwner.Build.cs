// Copyright Epic Games, Inc. All Rights Reserved.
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
