// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

		bool bWithAotHost = Target.bBuildEditor && Target.Platform == UnrealTargetPlatform.Win64;
		bool bWithNpu = Target.Platform == UnrealTargetPlatform.Android && Target.Architectures.Contains(UnrealArch.Arm64);

		if (bWithAotHost)
		{
			PrivateDependencyModuleNames.Add("TargetPlatform");
			PrivateDependencyModuleNames.Add("NNELiteRTAotHost");

			PrivateDefinitions.Add("WITH_NNE_LITERT_AOT_HOST=1");
		}
		else
		{
			PrivateDefinitions.Add("WITH_NNE_LITERT_AOT_HOST=0");
		}

		if (bWithNpu)
		{
			PrivateDependencyModuleNames.Add("ApplicationCore");

			PrivateDefinitions.Add("WITH_NNE_RUNTIME_LITERT_NPU=1");
		}
		else
		{
			PrivateDefinitions.Add("WITH_NNE_RUNTIME_LITERT_NPU=0");
		}

		if (bWithAotHost || bWithNpu)
		{
			PrivateDependencyModuleNames.Add("NNELiteRTNpuQualcomm");

			PrivateDefinitions.Add("WITH_NNE_LITERT_NPU_QUALCOMM=1");
		}
		else
		{
			PrivateDefinitions.Add("WITH_NNE_LITERT_NPU_QUALCOMM=0");
		}
	}
}
