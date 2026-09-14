// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class NaniteDisplacedMeshEditor : ModuleRules
	{
		public NaniteDisplacedMeshEditor(ReadOnlyTargetRules Target) : base(Target)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"AssetRegistry",
					"AssetTools",
					"Core",
					"CoreUObject",
					"DeveloperToolSettings",
					"EditorFramework",
					"EditorStyle",
					"Engine",
					"Json",
					"Landscape",
					"MeshDescription",
					"Projects",
					"PropertyEditor",
					"RenderCore",
					"RHI",
					"Slate",
					"SlateCore",
					"StaticMeshDescription",
					"TargetPlatform",
					"UnrealEd",
					"SourceControl",
				}
			);

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"EditorSubsystem",
					"NaniteDisplacedMesh"
				}
			);

			PrivateIncludePathModuleNames.AddRange(
				new string[] {
					"DerivedDataCache",
				}
			);

			// Hit in a transaction during from `FCoreUObjectDelegates::OnObjectPropertyChanged`.
			AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;
		}
	}
}
