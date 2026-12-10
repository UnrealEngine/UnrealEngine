// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool.Rules
{
	public class GameplayDebuggerTests : ModuleRules
	{
		public GameplayDebuggerTests(ReadOnlyTargetRules Target) : base(Target)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"AITestSuite",
					"AsyncFunctionResult",
					"Core",
					"CoreUObject",
					"CQTest",
					"Engine",
					"GameplayDebugger",
					"GameplayDebuggerEditor",
					"LevelEditor",
					"NavigationSystem",
					"UnrealEd",
				}
			);

			SetupGameplayDebuggerSupport(Target);
			// PIENetworkComponent's inline code calls into Iris
			SetupIrisSupport(Target);
		}
	}
}
