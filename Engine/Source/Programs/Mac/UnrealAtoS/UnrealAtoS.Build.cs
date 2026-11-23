// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class UnrealAtoS : ModuleRules
{
	public UnrealAtoS( ReadOnlyTargetRules Target ) : base(Target)
	{
		PrivateDependencyModuleNames.Add("MainLoop");
		PrivateIncludePathModuleNames.Add( "Launch" );
		bRequiresPlatformSDK = true;
	
		PrivateDependencyModuleNames.AddRange(
			new string[] 
			{ 
				"Core",
				"Projects",
                "ApplicationCore"
			}
			);
	}
}
