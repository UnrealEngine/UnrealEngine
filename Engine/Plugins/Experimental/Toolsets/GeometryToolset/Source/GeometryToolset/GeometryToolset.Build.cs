// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class GeometryToolset : ModuleRules
{
	public GeometryToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		IWYUSupport = IWYUSupport.Full;
		bUseUnity = true;

		PublicDependencyModuleNames.Add("Core");

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"CoreUObject",
			"Engine",
			"ToolsetRegistry",
			"UnrealEd",
		});
	}
}
