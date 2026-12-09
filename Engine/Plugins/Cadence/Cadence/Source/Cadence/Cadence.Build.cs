// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
					"CadenceInput",
					/** CadenceVisualDebugger.h's FCadenceVDFrameInfo derives from FChaosVDWrapperDataBase, which this provides even with CVD compiled out. */
					"ChaosVDRuntime"
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Analytics",
					"NetCore",
					/** The visual debugger's input records listen to UVerseReplicatedInputDataComponent::OnServerInputRaised and OnClientInputExecuted (and UCadenceInputSubsystem::OnClientRemoteInputFired). */
					"VerseInput",
					/** VerseInputReplicatedDataComponent.h's Verse bindings (VerseInteropStatics.h) link against it. */
					"VerseNative"
				}
			);

			/** PhysicsCore + Chaos + ChaosCore: the subsystem drives the solver and its resimulation. */
			SetupModulePhysicsSupport(Target);

			SetupIrisSupport(Target);
		}
	}
}
