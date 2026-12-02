// Copyright Epic Games, Inc. All Rights Reserved.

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
