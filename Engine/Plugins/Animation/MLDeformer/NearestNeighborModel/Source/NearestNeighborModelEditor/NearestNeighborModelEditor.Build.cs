// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class NearestNeighborModelEditor : ModuleRules
	{
		public NearestNeighborModelEditor(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"EditorSubsystem"
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"EditorFramework",
					"UnrealEd",
					"CoreUObject",
					"Engine",
					"InputCore",
					"Slate",
					"SlateCore",
					"EditorWidgets",
					"EditorStyle",
					"DesktopPlatform",
					"GeometryCache",
					"MLDeformerFramework",
					"MLDeformerFrameworkEditor",
					"NearestNeighborModel",
					"Projects",
					"Json",
					"PropertyEditor",
					"ToolWidgets",
					"ComputeFramework",
					"RenderCore",
					"RHI",
					"SkeletalMeshDescription",
				}
			);

			PrivateIncludePathModuleNames.AddRange(
				new string[]
				{
				}
			);
		}
	}
}
