// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class Cadence : ModuleRules
	{
		public Cadence(ReadOnlyTargetRules Target) : base(Target)
		{
			/** ONE module, not two: Engine cannot depend on EnhancedInput plugin, but Cadence (a plugin) can depend on both, so the bridge layer is gone. */
			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Engine",
					/** CadenceInputSubsystem.h carries UInputAction / FInputActionValue. */
					"EnhancedInput",
					"InputCore",
					/** CadenceInput plugin owns local per-frame recording of executed Enhanced Input delegates and replay; Cadence drives replay from resim driver. */
					"CadenceInput"
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"NetCore"
				}
			);

			/** PhysicsCore + Chaos + ChaosCore: the subsystem drives the solver and its resimulation. */
			SetupModulePhysicsSupport(Target);

			SetupIrisSupport(Target);
		}
	}
}
