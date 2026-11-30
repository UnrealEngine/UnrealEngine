// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class TextureSynthesisShaders : ModuleRules
{
	public TextureSynthesisShaders(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		// The bakes are too slow unoptimized, also in DebugGame, which otherwise compiles plugins without optimization.
		OptimizeCode = CodeOptimization.Always;

		// Byte parity with the Stylization App: the CPU ports of its float32 arithmetic (the FNv1 sampling map and the lip
		// signed distance) need IEEE semantics without fused or reordered operations.
		FPSemantics = FPSemanticsMode.Precise;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core", "RenderCore", "RHI", "TextureSynthesisCore"
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"ImageCore", "ImageWrapper", "Json", "Projects"
		});
	}
}
