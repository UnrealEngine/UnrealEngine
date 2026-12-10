// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
