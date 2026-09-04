// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class JOULECore : ModuleRules
{
	public JOULECore(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.NoPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Eigen"
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"HTTPServer",
			"Projects"
		});

		MinCpuArchX64 = MinimumCpuArchitectureX64.AVX2;
		OptimizeCode = CodeOptimization.Always;
		FPSemantics = FPSemanticsMode.Default;
		CppCompileWarningSettings.ShadowVariableWarningLevel = WarningLevel.Off;
		bEnableExceptions = true;

		// Temporary
		bDisableStaticAnalysis = true;
	}
}
