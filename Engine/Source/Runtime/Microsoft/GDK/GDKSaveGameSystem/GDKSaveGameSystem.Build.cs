// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class GDKSaveGameSystem : ModuleRules
{
	public GDKSaveGameSystem( ReadOnlyTargetRules Target) : base(Target)
	{
		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			BinariesSubFolder = "GDK";
		}

		PrivateDependencyModuleNames.AddRange(new string[]
			{
				"Core",
				"Engine",
				"ApplicationCore",
				"GRDK",
				"GDKRuntime",
			});
	}
}
