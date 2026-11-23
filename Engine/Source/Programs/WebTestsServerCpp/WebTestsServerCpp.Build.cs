// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class WebTestsServerCpp : ModuleRules
{
	public WebTestsServerCpp(ReadOnlyTargetRules Target) : base(Target)
	{
		bUseUnity = false;

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"ApplicationCore",
				"MainLoop",
				"Projects",
				"HTTPServer",
				"WebSocketServer",
				"Sockets",
				"Json",
			});
	}
}
