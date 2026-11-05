// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class AIAwarenessTrace : ModuleRules
	{
		public AIAwarenessTrace(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[] {
					"Core",
					"TraceLog"
				}
			);
		}
	}
}
