// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class EntityDataLayers : ModuleRules
{
	public EntityDataLayers(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		SetupVerse("/UnrealEngine.com/EntityDataLayers", VerseScope.InternalAPI);

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"Entity",
			"EntityStreaming",
			"VerseNative",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Component",
			"EntitySimulation",
			"Verse",
			"VerseSimulation",
		});
	}
}
