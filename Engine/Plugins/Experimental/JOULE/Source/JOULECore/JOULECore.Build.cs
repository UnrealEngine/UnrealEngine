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
		OptimizeCode = CodeOptimization.Always;
		FPSemantics = FPSemanticsMode.Default;
		CppCompileWarningSettings.ShadowVariableWarningLevel = WarningLevel.Off;
		bEnableExceptions = false;

		// Temporary
		bDisableStaticAnalysis = true;
	}
}
