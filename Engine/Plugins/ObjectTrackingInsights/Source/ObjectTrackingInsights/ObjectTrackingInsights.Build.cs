// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class ObjectTrackingInsights : ModuleRules
	{
		public ObjectTrackingInsights(ReadOnlyTargetRules Target) : base(Target)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"AppFramework",
					"ApplicationCore",
					"Core",
					"CoreUObject",
					"GeometryCore",
					"InputCore",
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
