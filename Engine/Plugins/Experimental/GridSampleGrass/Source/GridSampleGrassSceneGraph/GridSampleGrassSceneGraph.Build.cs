// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class GridSampleGrassSceneGraph : ModuleRules
{
	public GridSampleGrassSceneGraph(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		SetupVerse("/UnrealEngine.com", VerseScope.InternalAPI);
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "Entity", "VerseNative", "GridSampleGrass", "VerseAssets", "Execution" });
		PrivateDependencyModuleNames.AddRange(new[] { "Component", "Verse", "VerseEngine", "VerseSimulation", "EpicGamesEngineRestricted" });
		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.AddRange(new[] { "PropertyEditor", "UnrealEd", "Slate", "SlateCore", "InputCore", "EntityEditor", "VerseAssetsEditor", "AssetRegistry", "RenderCore" });
			if (Target.WithAutomationTests)
			{
				PrivateDependencyModuleNames.AddRange(new[] { "RenderCore", "Renderer", "RHI", "BlueprintGraph" });
			}
		}
	}
}
