// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class TextureSynthesisCore : ModuleRules
{
	public TextureSynthesisCore(ReadOnlyTargetRules Target) : base(Target)
	{
		// Precise floating point on every target: the linear model's results are bit-exact (no contraction or reordering);
		// a game target would otherwise use fast floating point.
		FPSemantics = FPSemanticsMode.Precise;

		// The synthesis runs optimized in every configuration, also in DebugGame, which otherwise compiles project plugins
		// without optimization.
		OptimizeCode = CodeOptimization.Always;

		AutoRTFM.DefaultMode = AutoRTFMMode.Uninstrumented;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Json",
			"Projects",
		});
	}
}
