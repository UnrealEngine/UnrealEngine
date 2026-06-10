// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseVMSocketDebugger : ModuleRules
{
	public VerseVMSocketDebugger(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Json",
				"Sockets"
			}
		);
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Sockets"
			}
		);

		SetupVerse();

		bDisableAutoRTFMInstrumentation = true;
		bInjectAutoRTFMAttributeDisables = true;
	}
}
