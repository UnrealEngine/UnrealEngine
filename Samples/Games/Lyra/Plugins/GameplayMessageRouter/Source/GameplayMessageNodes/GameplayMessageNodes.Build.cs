// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class GameplayMessageNodes : ModuleRules
{
	public GameplayMessageNodes(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange([
			"Core",
			"CoreUObject",
			"Engine",
			"PropertyEditor",
			"GameplayMessageRuntime",
			"UnrealEd"
		]);

		PublicDependencyModuleNames.AddRange([
			"BlueprintGraph",
		]);

		PrivateIncludePaths.AddRange([
		]);

		PublicIncludePaths.AddRange([
		]);
	}
}
