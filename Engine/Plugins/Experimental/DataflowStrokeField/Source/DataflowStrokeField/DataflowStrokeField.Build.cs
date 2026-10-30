// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class DataflowStrokeField : ModuleRules
	{
		public DataflowStrokeField(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"DataflowCore",
					"DataflowNodes",
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Chaos",
					"DataflowEngine",
					"Engine",
					"DynamicMesh",
					"GeometryCore",
				}
			);
		}
	}
}
