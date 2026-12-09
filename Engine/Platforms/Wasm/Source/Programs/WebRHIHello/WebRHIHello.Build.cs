// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class WebRHIHello : ModuleRules
{
	public WebRHIHello(ReadOnlyTargetRules Target) : base(Target)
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
