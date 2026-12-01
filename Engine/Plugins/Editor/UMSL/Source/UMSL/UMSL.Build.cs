// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class UMSL : ModuleRules
{
	public UMSL(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"RenderCore",
				"RHI",
			}
		);
	}
}
