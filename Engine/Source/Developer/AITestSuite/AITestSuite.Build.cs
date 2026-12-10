// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
			// the path following agent tests' custom nav link implements INavLinkCustomInterface
			PrivateDependencyModuleNames.Add("NavigationSystem");
			SetupGameplayDebuggerSupport(Target);
			
			// CQTest links EngineSettings only when the editor is built, so it cannot link in a game target.
			bool bUseCQTest = Target.bBuildDeveloperTools && Target.bBuildEditor;
			if (bUseCQTest)
			{
				PrivateDependencyModuleNames.Add("CQTest");
				// the Visual Logger reader cases read the LogVisualizer store, which only the CQTest build needs
				PrivateDependencyModuleNames.Add("LogVisualizer");
				// the AI Move To cases end the PIE session their test map starts
				PrivateDependencyModuleNames.Add("UnrealEd");
			}

			PrivateDefinitions.Add("WITH_AITESTSUITE_CQTEST=" + (bUseCQTest ? "1" : "0"));

			PrecompileForTargets = PrecompileTargetsType.Any;

			PublicDefinitions.Add("WITH_AITESTSUITE 1");
		}
	}
}
