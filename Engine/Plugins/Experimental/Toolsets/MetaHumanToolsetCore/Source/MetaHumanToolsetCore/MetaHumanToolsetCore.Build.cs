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
			"AsyncFunctionResult",
			"CaptureUtilsEditor",   // FCaptureProgressNotifier, which FMetaHumanToolsetNotifier forwards to
		});
	}
}
