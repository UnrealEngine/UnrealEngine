// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool.Rules
{
	public class DrawPrimitiveDebugger : ModuleRules
	{
		public DrawPrimitiveDebugger(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[] {
					"Core",
					"CoreUObject",
					"Engine"
				});

			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"RenderCore",
					"InputCore",
					"SlateCore",
					"Slate",
					"DeveloperSettings",
					"RHI",
				});

			// Renderer is only reached via FViewDebugInfo under WITH_PRIMITIVE_DEBUGGER (= !UE_BUILD_SHIPPING && !UE_SERVER)
			if (Target.Type != TargetType.Server)
			{
				PrivateDependencyModuleNames.Add("Renderer");
			}

			PrivateIncludePathModuleNames.Add("Settings");

			// TODO: Decide whether Test builds should also remain restricted
			if (Target.bBuildDeveloperTools || (Target.Configuration != UnrealTargetConfiguration.Shipping))
			{
				PrecompileForTargets = PrecompileTargetsType.Any;
			}
		}
	}
}