// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class MassAIDebugTests : ModuleRules
	{
		public MassAIDebugTests(ReadOnlyTargetRules Target) : base(Target)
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
					"MassCommon",
					"MassCore",
					"MassEntity",
					"UnrealEd",
				}
			);

			SetupGameplayDebuggerSupport(Target);
			// PIENetworkComponent's inline code calls into Iris
			SetupIrisSupport(Target);
		}
	}
}
