// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class CadenceTests : ModuleRules
	{
		public CadenceTests(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Engine",
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Cadence",
					/** CadencePlayerInput, which Cadence records and replays. */
					"CadenceInput",
					/** The solver the fixture waits out under p.AsyncPhysicsBlockMode 2. */
					"Chaos",
					"EnhancedInput",
					"InputCore",
					"VerseNative",
					"VersePredicts",
				}
			);
		}
	}
}
