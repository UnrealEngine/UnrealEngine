// Copyright Epic Games, Inc. All Rights Reserved.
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
