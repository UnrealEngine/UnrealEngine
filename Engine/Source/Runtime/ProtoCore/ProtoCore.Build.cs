// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ProtoCore : ModuleRules
{
	public ProtoCore(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
			}
		);
	}
}
