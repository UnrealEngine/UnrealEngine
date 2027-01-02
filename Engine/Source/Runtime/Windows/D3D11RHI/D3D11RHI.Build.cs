// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using UnrealBuildTool;

[SupportedPlatformGroups("Windows")]
public class D3D11RHI : ModuleRules
{
	public D3D11RHI(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateIncludePathModuleNames.AddAll(
			"HeadMountedDisplay", // The HMD interface is found through modular features, so only its header is needed.
			"Shaders"
		);

		PrivateDependencyModuleNames.AddAll(
			"CoreUObject",
			"RHICore",
			"RenderCore",
			"TraceLog"
		);

		PublicIncludePathModuleNames.AddAll(
			"DX11"
		);

		PublicDependencyModuleNames.AddAll(
			"Core",
			"RHI"
		);

		if (Target.IsInPlatformGroup(UnrealPlatformGroup.Windows))
		{
			PublicDependencyModuleNames.Add("WindowsD3D");
		}

		AddEngineThirdPartyPrivateStaticDependencies(Target, "AMD_AGS");
		AddEngineThirdPartyPrivateStaticDependencies(Target, "DX11");
		AddEngineThirdPartyPrivateStaticDependencies(Target, "IntelExtensionsFramework");
		AddEngineThirdPartyPrivateStaticDependencies(Target, "NVAftermath");
		AddEngineThirdPartyPrivateStaticDependencies(Target, "NVAPI");
	}
}
