// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class AITestSuite : ModuleRules
	{
        public AITestSuite(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Engine",
					"GameplayTasks",
					"AIModule",
				}
				);

			// the Gameplay Debugger scripting test proxy header includes both; private, so the dependants do not inherit them
			PrivateDependencyModuleNames.Add("AsyncFunctionResult");
			SetupGameplayDebuggerSupport(Target);
			
			// CQTest links EngineSettings only when the editor is built, so it cannot link in a game target.
			bool bUseCQTest = Target.bBuildDeveloperTools && Target.bBuildEditor;
			if (bUseCQTest)
			{
				PrivateDependencyModuleNames.Add("CQTest");
				// the Visual Logger reader cases read the LogVisualizer store and query NavigationSystem
				// only the CQTest build needs them
				PrivateDependencyModuleNames.Add("LogVisualizer");
				PrivateDependencyModuleNames.Add("NavigationSystem");
			}

			PrivateDefinitions.Add("WITH_AITESTSUITE_CQTEST=" + (bUseCQTest ? "1" : "0"));

			PrecompileForTargets = PrecompileTargetsType.Any;

			PublicDefinitions.Add("WITH_AITESTSUITE 1");
		}
	}
}
