// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using EpicGames.Core;

public class GDKDLCSupport : ModuleRules
{
	public GDKDLCSupport(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddAll( 
			"GRDK",
			"GDKRuntime",
            "GDKPackageManifest",	
			"Core",
			"CoreUObject",
			"Engine",
			"Projects",
			"AssetRegistry"
		);

		PublicIncludePathModuleNames.Add("GDKRuntime");
	}
}
