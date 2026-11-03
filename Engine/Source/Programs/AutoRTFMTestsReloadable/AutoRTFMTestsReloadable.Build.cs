// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

// A small module that AutoRTFMTests loads only by name, so that in a modular build it is an image of
// its own that nothing links against, and unloading it really unloads its code. Tests use it to
// check what happens when an image is loaded, unloaded and loaded again within one process.
public class AutoRTFMTestsReloadable : ModuleRules
{
	public AutoRTFMTestsReloadable(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.Add("Core");
		PCHUsage = PCHUsageMode.NoPCHs;
	}
}
