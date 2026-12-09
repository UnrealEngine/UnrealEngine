// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class ModelContextProtocol : ModuleRules
{
	public ModelContextProtocol(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		bAllowUETypesInNamespaces = true;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"DeveloperSettings",
				"HTTPServer",
				"JsonUtilities",
				"Json"
			});

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"ImageWrapper",
				"ToolsetRegistry"
			});
	}
}
