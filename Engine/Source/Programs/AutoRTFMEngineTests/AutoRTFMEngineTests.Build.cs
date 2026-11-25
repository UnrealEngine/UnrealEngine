// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AutoRTFMEngineTests : ModuleRules
{
	public AutoRTFMEngineTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicIncludePathModuleNames.Add("Launch");
		PrivateIncludePathModuleNames.Add("DerivedDataCache");

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AIModule",
				"ApplicationCore",
				"AutomationController",
				"AutomationWorker",
				"Core",
				"CustomizableObject",
				"Engine",
				"MainLoop",
				"GeometryCore",
				"HeadMountedDisplay",
				"HTTP",
				"InstallBundleManager",
				"MediaUtils",
				"MRMesh",
				"MoviePlayer",
				"MoviePlayerProxy",
				"MovieScene",
				"Navmesh",
				"NavigationSystem",
				"PreLoadScreen",
				"Projects",
				"SessionServices",
				"SlateNullRenderer",
				"SlateRHIRenderer",
				"ProfileVisualizer",
				"RenderCore",
				"Renderer",
				"UnrealEngineExperimental",
				"Verse",
				"VerseColors",
				"VersePrint",
				"UnrealEngineExperimental",
			}
		);

		if (Target.bCompileAgainstEditor)
		{
			// RequiredProgramMainCPPInclude.h #includes Runtime/Launch/Private/LaunchEngineLoop.cpp
			// which #includes files from the UnrealEd target.
			// Adding Launch as a dependency is not sufficient as UnrealEd is a private
			// dep of Launch.
			PrivateDependencyModuleNames.Add("UnrealEd");
			PrivateDependencyModuleNames.Add("ContentBrowserAssetDataSource");
			PrivateDependencyModuleNames.Add("Niagara");
			PrivateDependencyModuleNames.Add("GLTFExporter");

			// With the editor, CustomizableObject reaches for this module from code that runs in
			// transactions, so the tests must be able to load it before entering one.
			PrivateDependencyModuleNames.Add("CustomizableObjectEditor");
		}
	}
}
