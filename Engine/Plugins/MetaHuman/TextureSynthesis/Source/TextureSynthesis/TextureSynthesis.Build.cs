// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class TextureSynthesis : ModuleRules
{
	public TextureSynthesis(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		// The CPU parts must run at full speed in every configuration. DebugGame otherwise compiles project plugins without optimization.
		OptimizeCode = CodeOptimization.Always;

		// The skin color path and the picker slices reproduce the app's float64 arithmetic byte for byte. That needs IEEE
		// semantics: no fused multiply-add beyond the explicit std::fma calls and no reordered sums. A game target would
		// otherwise default to fast floating point. The module links the dynamic C runtime (the engine default), whose pow,
		// cbrt, atan2, sin, cos and exp are the functions the app's numpy calls on Windows.
		FPSemantics = FPSemanticsMode.Precise;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core", "CoreUObject", "Engine", "ImageCore"
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"ImageWrapper", "Json", "RenderCore", "RHI", "TextureSynthesisCore", "TextureSynthesisShaders"
		});

		// The folder pickers of the config asset exist only in the editor.
		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.AddRange(new string[]
			{
				"DesktopPlatform", "Slate", "SlateCore"
			});
		}
	}
}
