// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class OpenXRSpatialEntitiesEditor : ModuleRules
	{
		public OpenXRSpatialEntitiesEditor(ReadOnlyTargetRules Target)
			: base(Target)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Engine",
					"OpenXRSpatialEntities",
					"UnrealEd",
				}
			);
		}
	}
}
