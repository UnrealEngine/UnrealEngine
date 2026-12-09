// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class MassGameplayToolset : ModuleRules
{
	public MassGameplayToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.Add("Core");

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"CoreUObject",
			"Engine",
			"MassActors",
			"MassCommon",
			"MassCore",
			"MassEntity",
			"MassSpawner",
			"ToolsetRegistry",
		});

		if (Target.bBuildEditor == true)
		{
			// Editor-only: UnrealEd for GEditor/transactions, MassGameplayEditor for the
			// trait-provider lookup used to enrich validation messages.
			PrivateDependencyModuleNames.AddRange(new string[]
			{
				"MassGameplayEditor",
				"UnrealEd",
			});
		}
	}
}
