// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
public class SubmitToolCore : ModuleRules
{
	public SubmitToolCore(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicIncludePathModuleNames.AddRange(
			new string[] {
				"TargetPlatform"
			}
		);

		PublicDependencyModuleNames.AddRange(
			new string[] {
				"SlateCore"
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Analytics",
				"AppFramework",
				"Core",
				"CoreUObject",
				"Json",
				"OutputLog",
				"Slate"
			}
		);
	}
}
