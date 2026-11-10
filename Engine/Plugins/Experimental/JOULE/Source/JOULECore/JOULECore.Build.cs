// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;
using UnrealBuildTool;

public class JOULECore : ModuleRules
{
	public JOULECore(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.NoPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject"
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Eigen"
		});

		PrivateIncludePaths.Add(Path.GetDirectoryName(ModuleDirectory));

		MinCpuArchX64 = MinimumCpuArchitectureX64.AVX2;

		// UE-412240: keep Eigen's heap and layout ABI the same as the SSE modules that link into the same binary.
		PrivateDefinitions.Add("EIGEN_MAX_ALIGN_BYTES=16");
		PrivateDefinitions.Add("EIGEN_MAX_STATIC_ALIGN_BYTES=16");
		PrivateDefinitions.Add("EIGEN_MALLOC_ALREADY_ALIGNED=1");

		OptimizeCode = CodeOptimization.Always;
		FPSemantics = FPSemanticsMode.Default;
		CppCompileWarningSettings.ShadowVariableWarningLevel = WarningLevel.Off;
		bEnableExceptions = false;

		// Temporary
		bDisableStaticAnalysis = true;
	}
}
