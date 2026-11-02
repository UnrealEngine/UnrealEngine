// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class CadenceVDEditor : ModuleRules
	{
		public CadenceVDEditor(ReadOnlyTargetRules Target) : base(Target)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					/** FCadenceVDFrameInfo, the struct the game-thread tracks trace per frame. */
					"Cadence",
					"ChaosVD",
					"ChaosVDData",
					"Core",
					"CoreUObject",
					"Engine",
					"PropertyEditor",
					"SlateCore",
					"TraceServices"
				}
			);

			/** Chaos and ChaosVDRuntime: the data processor reads CVD's trace types. */
			SetupModulePhysicsSupport(Target);
		}
	}
}
