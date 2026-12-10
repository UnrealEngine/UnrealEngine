// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class VerseVMSocketDebugger : ModuleRules
{
	public VerseVMSocketDebugger(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Json",
				"Sockets"
			}
		);
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Sockets"
			}
		);

		// Remote debug adapters connect with TLS.
		if (bPlatformSupportsOpenSSL)
		{
			PrivateDependencyModuleNames.Add("SSL");
			AddEngineThirdPartyPrivateStaticDependencies(Target, "OpenSSL");
		}
		else
		{
			PrivateDefinitions.Add("WITH_SSL=0");
		}

		SetupVerse();

		AutoRTFM.DefaultMode = AutoRTFMMode.Disabled;
	}

	// Copied from DTLSHandlerComponent.Build.cs.
	protected virtual bool bPlatformSupportsOpenSSL
	{
		get
		{
			return
				Target.Platform == UnrealTargetPlatform.Mac ||
				Target.Platform == UnrealTargetPlatform.Win64 ||
				Target.IsInPlatformGroup(UnrealPlatformGroup.Unix) ||
				Target.Platform == UnrealTargetPlatform.IOS ||
				Target.Platform == UnrealTargetPlatform.Android;
		}
	}
}
