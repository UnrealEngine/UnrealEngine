// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;
using System.IO;

public class OnlineServicesEpicCommon : ModuleRules
{
	public OnlineServicesEpicCommon(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"OnlineServicesCommon"
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"EOSSDK",
				"EOSShared",
				"OnlineServicesInterface"
			}
		);

		if (Target.Platform == UnrealTargetPlatform.IOS)
		{
			// IOS/IOSEOSAuthLoginOptions.cpp includes eos_ios.h, which imports UIKit.
			bRequiresPlatformSDK = true;
			PublicWeakFrameworks.Add("AuthenticationServices");
			PrivateDependencyModuleNames.Add("ApplicationCore");
		}
	}
}
