// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class NNERuntimeCoreMLUtils : ModuleRules
{
	public NNERuntimeCoreMLUtils(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.Add("Core");
		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.AddRange
			(
				new string[]
				{
					"Json",
					"CoreMLModelFormat"
				}
			);
		}
	}
}
