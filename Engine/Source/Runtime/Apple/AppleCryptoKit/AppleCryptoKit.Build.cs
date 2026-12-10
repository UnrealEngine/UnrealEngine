// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using UnrealBuildTool;

[SupportedPlatformGroups("Apple")]
public class AppleCryptoKit : ModuleRules
{
	public AppleCryptoKit(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
			});

		// CryptoKit is a Swift-only framework, so point it at a minimal bridging header here.
		SwiftInteropHeader = Path.Combine(ModuleDirectory, "Private/Apple/AppleCryptoKitToSwift.h");
	}
}
