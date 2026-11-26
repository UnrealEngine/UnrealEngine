// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class OnlineServicesEpicAccount : ModuleRules
{
	public OnlineServicesEpicAccount(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"EOSSDK",
				"EOSShared",
				"OnlineServicesCommon",
				"OnlineServicesEpicCommon"
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"CoreOnline",
				"CoreUObject",
				"OnlineServicesInterface"
			}
		);
	}
}
