// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class UnrealAssetStringify : ModuleRules
{
	public UnrealAssetStringify(ReadOnlyTargetRules Target) : base(Target)
	{
		bTreatAsEngineModule = true;
		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"MainLoop",
				"CoreUObject",
				"Projects", // required for project manager..
				"JsonObjectGraph",
				"EdGraphStandalone",
				"DataTableStandalone"
			}
		);
	}
}
