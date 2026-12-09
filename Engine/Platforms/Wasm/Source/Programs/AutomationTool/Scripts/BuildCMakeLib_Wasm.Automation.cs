// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using AutomationTool;
using EpicGames.Core;
using UnrealBuildTool;

static class BuildCMakeLibWasmSDK
{
	// The CMake toolchain file locates the compiler through EMSDK.
	// AutomationTool only sets up AutoSDK for platforms that are enabled in DataDrivenPlatformInfo.ini,
	// and Wasm is disabled by default. Validate and set up the SDK here when that was skipped.
	public static void SetupEnvironment()
	{
		// An SDK that was selected explicitly takes precedence over AutoSDK.
		if (!String.IsNullOrEmpty(Environment.GetEnvironmentVariable("EMSDK")))
		{
			return;
		}

		UEBuildPlatformSDK SDK = UEBuildPlatformSDK.GetSDKForPlatform(nameof(UnrealTargetPlatform.Wasm));
		SDK?.AllowOnHostAndManageSDK();

		if (String.IsNullOrEmpty(Environment.GetEnvironmentVariable("EMSDK")))
		{
			throw new AutomationException("Unable to find the Emscripten SDK. Set EMSDK by running emsdk_env, or install the Wasm AutoSDK.");
		}
	}
}

class NMakeTargetPlatform_Wasm : BuildCMakeLib.NMakeTargetPlatform
{
	private readonly string Architecture;

	public NMakeTargetPlatform_Wasm(string Architecture)
	{
		this.Architecture = Architecture;
	}

	public override string PlatformOrGroupName => nameof(UnrealTargetPlatform.Wasm);
	public override string StaticLibraryExtension => "a";
	public override string VariantDirectory => Architecture;
	public override bool IsPlatformExtension => true;

	public override void SetupTargetLib(BuildCMakeLib.TargetLib TargetLib, string TargetConfiguration)
	{
		BuildCMakeLibWasmSDK.SetupEnvironment();
		base.SetupTargetLib(TargetLib, TargetConfiguration);
	}
}

class MakefileTargetPlatform_Wasm : BuildCMakeLib.MakefileTargetPlatform
{
	private readonly string Architecture;

	public MakefileTargetPlatform_Wasm(string Architecture)
	{
		this.Architecture = Architecture;
	}
	public override string PlatformOrGroupName => nameof(UnrealTargetPlatform.Wasm);
	public override string StaticLibraryExtension => "a";
	public override string VariantDirectory => Architecture;

	public override bool IsPlatformExtension => true;

	public override void SetupTargetLib(BuildCMakeLib.TargetLib TargetLib, string TargetConfiguration)
	{
		BuildCMakeLibWasmSDK.SetupEnvironment();
		base.SetupTargetLib(TargetLib, TargetConfiguration);
	}
}

class NinjaBuildTargetPlatform_Wasm : BuildCMakeLib.NinjaBuildTargetPlatform
{
	private readonly string Architecture;

	public NinjaBuildTargetPlatform_Wasm(string Architecture)
	{
		this.Architecture = Architecture;
	}
	public override string PlatformOrGroupName => nameof(UnrealTargetPlatform.Wasm);
	public override string StaticLibraryExtension => "a";
	public override string VariantDirectory => Architecture;

	public override bool IsPlatformExtension => true;

	public override void SetupTargetLib(BuildCMakeLib.TargetLib TargetLib, string TargetConfiguration)
	{
		BuildCMakeLibWasmSDK.SetupEnvironment();
		base.SetupTargetLib(TargetLib, TargetConfiguration);
	}
}
