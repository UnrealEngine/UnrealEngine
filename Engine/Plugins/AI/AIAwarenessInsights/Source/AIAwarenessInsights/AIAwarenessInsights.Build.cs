// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class AIAwarenessInsights : ModuleRules
	{
		public AIAwarenessInsights(ReadOnlyTargetRules Target) : base(Target)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"Core",
					"CoreUObject",
					"InputCore",
					"ObjectTrackingInsights",
					"Slate",
					"SlateCore",
					"TraceAnalysis",
					"TraceInsights",
					"TraceInsightsCore",
					"TraceServices"
				}
			);
		}
	}
}
