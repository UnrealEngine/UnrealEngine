// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VersePersonaMetadata : ModuleRules
{
	public VersePersonaMetadata(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/UnrealEngine.com/Conversations", VerseScope.PublicAPI, VerseVNI.Disabled);

		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		bRequiresImplementModule = true;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"VerseNative",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"CoreUObject",
				"Solaris",
				"VerseCompiler",
				"VerseVMCodeGen",
			}
		);

		ShortName = "VPersonaMeta";
	}
}
