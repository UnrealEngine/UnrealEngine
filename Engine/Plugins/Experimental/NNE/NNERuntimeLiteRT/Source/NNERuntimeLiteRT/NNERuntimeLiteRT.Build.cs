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
			"NNELiteRT",
			"NNELiteRTAbseil",
			"NNELiteRTCxx",
			"Projects"
		});

		if (Target.bBuildEditor && Target.Platform == UnrealTargetPlatform.Win64)
		{
			PrivateDependencyModuleNames.Add("TargetPlatform");
			PrivateDependencyModuleNames.Add("NNELiteRTAotHost");

			PublicDefinitions.Add("WITH_NNE_LITERT_AOT_HOST=1");
		}
		else
		{
			PublicDefinitions.Add("WITH_NNE_LITERT_AOT_HOST=0");
		}

		if (Target.Platform == UnrealTargetPlatform.Android && Target.Architectures.Contains(UnrealArch.Arm64))
		{
			PrivateDependencyModuleNames.Add("ApplicationCore");

			PrivateDefinitions.Add("WITH_NNE_RUNTIME_LITERT_NPU=1");
		}
		else
		{
			PrivateDefinitions.Add("WITH_NNE_RUNTIME_LITERT_NPU=0");
		}

		// if ((Target.bBuildEditor && Target.Platform == UnrealTargetPlatform.Win64) ||
		// 	(Target.Platform == UnrealTargetPlatform.Android && Target.Architectures.Contains(UnrealArch.Arm64)))
		// {
		// 	PrivateDependencyModuleNames.Add("NNELiteRTNpuQualcomm");

		// 	PublicDefinitions.Add("WITH_NNE_LITERT_NPU_QUALCOMM=1");
		// }
		// else
		// {
			PublicDefinitions.Add("WITH_NNE_LITERT_NPU_QUALCOMM=0");
		// }
	}
}
