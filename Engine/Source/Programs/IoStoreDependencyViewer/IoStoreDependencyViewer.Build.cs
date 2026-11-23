// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class IoStoreDependencyViewer : ModuleRules
{
	public IoStoreDependencyViewer(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicIncludePaths.Add("Runtime/Launch/Public");
		PrivateIncludePaths.Add("Runtime/Launch/Private");

		// Add internal include paths for IoStore
		PrivateIncludePaths.Add("Runtime/Core/Internal");
		PrivateIncludePaths.Add("Runtime/Experimental/IoStore/OnDemandCore/Internal");

		// Enable exceptions for IoStoreOnDemandUtilities
		bEnableExceptions = true;

		PrivateDependencyModuleNames.AddRange(new string[] {
			"ApplicationCore",
			"BuildSettings",
			"Core",
			"MainLoop",
			"CoreUObject",
			"DesktopPlatform",
			"HTTP",
			"ImageWrapper",
			"InputCore",
			"IoStoreOnDemand",
			"IoStoreOnDemandCore",
			"IoStoreOnDemandUtilities",
			"Json",
			"JsonUtilities",
			"PakFile",
			"Projects",
			"RSA",
			"Slate",
			"SlateCore",
			"StandaloneRenderer",
		});
	}
}
