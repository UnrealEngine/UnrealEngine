// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class NNERuntimeLiteRT : ModuleRules
{
	public NNERuntimeLiteRT(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"NNE",
			// "NNELiteRT",
			// "NNELiteRTAbseil",
			// "NNELiteRTCxx",
			"Projects"
		});

		PublicDefinitions.Add("WITH_NNE_RUNTIME_LITERT=0");
	}
}
