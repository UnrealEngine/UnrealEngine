// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class NavDrivablePath : ModuleRules
{
	public NavDrivablePath(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"NavigationSystem",
			}
		);

		// FGraphAStar and FRecastGraphWrapper come from AIModule, which no public header needs.
		PrivateDependencyModuleNames.Add("AIModule");

		// The corridor re-search runs FGraphAStar over FRecastGraphWrapper, whose filter takes Detour types. Targets with bCompileRecast=false
		// compile the planner down to stubs that fail every plan, the way NavMeshToolset does.
		if (Target.bCompileRecast)
		{
			PrivateDependencyModuleNames.Add("Navmesh");
		}
	}
}
