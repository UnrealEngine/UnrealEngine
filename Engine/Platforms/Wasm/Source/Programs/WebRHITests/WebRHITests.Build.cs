// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class WebRHITests : ModuleRules
{
	public WebRHITests(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicIncludePathModuleNames.Add("Launch");
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"ApplicationCore",
				"Core",
				"MainLoop",
				"Projects",
				"RHI",
				"WebRHI",
			});
	}
}
