// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AsyncFunctionResult : ModuleRules
{
	public AsyncFunctionResult(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Json",
				"JsonUtilities",
			}
			);

		if (Target.bBuildEditor)
		{
			// FTransactionBufferOverride redirects GEditor->Trans, which only exists in editor builds.
			PrivateDependencyModuleNames.Add("UnrealEd");
		}
	}
}
