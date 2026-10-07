// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MetaHumanToolsetCore : ModuleRules
{
	public MetaHumanToolsetCore(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Slate",       // FSlateNotificationManager / SNotificationItem - the progress toast
			"SlateCore",
			"OutputLog",   // FOutputLogModule::FocusOutputLog, from the failed toast's hyperlink
		});
	}
}
