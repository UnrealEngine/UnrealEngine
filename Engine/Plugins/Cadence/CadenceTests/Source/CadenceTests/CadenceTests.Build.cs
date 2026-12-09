// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
