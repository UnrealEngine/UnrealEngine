// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;
using System;
using EpicGames.Core;

[FileSetWatch("ShaderCacheCode", "Public/DataDrivenShaderPlatformInfo.h")]
[FileSetWatch("ShaderCacheCode", "Private/DataDrivenShaderPlatformInfo.cpp")]
[FileSetWatch("ShaderCacheCode", "Public/RHIShaderPlatform.h")]
[FileSetWatch("ShaderCacheCode", "Public/RHIShaderFormatDefinitions.inl")]
public class RHI : ModuleRules
{
	public RHI(ReadOnlyTargetRules Target) : base(Target)
	{
		bRequiresPlatformSDK = true;

		PrivateDependencyModuleNames.Add("Core");
		PrivateDependencyModuleNames.Add("TraceLog");
		PrivateDependencyModuleNames.Add("ApplicationCore");
		PrivateDependencyModuleNames.Add("Cbor");
		if (Target.Platform.IsInGroup(UnrealPlatformGroup.Windows))
		{
			PrivateDependencyModuleNames.Add("WindowsD3D");
		}

		// Platforms append their entries in UEBuildPlatform.AddPlatformStaticShaders
		FilesToGenerate.Add("RHIStaticShaderPlatformNames.gen.cpp", [
			"#include \"RHIStaticShaderPlatformNames.h\"",
			"RHI_API FStaticNameMapEntry GStaticShaderNames[] = ",
			"{",
			"	{ nullptr, nullptr, 0 },",
			"};"
		]);

		PublicDefinitions.AddDefinition("WITH_MGPU", Target.Platform.IsInGroup(UnrealPlatformGroup.Windows) && Target.Platform.IsInGroup(UnrealPlatformGroup.Desktop));

		// A game without Engine gets NullDrv, D3D12 and Vulkan. The other drivers depend on Engine.
		bool bWithEngine = Target.bCompileAgainstEngine;
		if (bWithEngine || Target.Type != TargetRules.TargetType.Program)
		{
			DynamicallyLoadedModuleNames.Add("NullDrv");

			if (Target.Type != TargetRules.TargetType.Server)   // Dedicated servers should skip loading everything but NullDrv
			{
				// Always disable for Shipping builds. Disable by default in Test builds but allow the target to force enable it.
				if (Target.Configuration != UnrealTargetConfiguration.Shipping && (Target.Configuration != UnrealTargetConfiguration.Test || Target.bTrackRHIResourceInfoForTest))
				{
					PublicDefinitions.Add("RHI_WANT_RESOURCE_INFO=1");
				}

				if (Target.Platform.IsInGroup(UnrealPlatformGroup.Windows))
				{
					if (bWithEngine)
					{
						DynamicallyLoadedModuleNames.Add("D3D11RHI");
					}
					DynamicallyLoadedModuleNames.Add("D3D12RHI");
				}

				// UEBuildAndroid.cs adds VulkanRHI for Android builds if it is enabled
				if (Target.Platform.IsInGroup(UnrealPlatformGroup.Windows) || Target.IsInPlatformGroup(UnrealPlatformGroup.Unix))
				{
					DynamicallyLoadedModuleNames.Add("VulkanRHI");
				}

				if (bWithEngine && (Target.Platform.IsInGroup(UnrealPlatformGroup.Windows) ||
					(Target.IsInPlatformGroup(UnrealPlatformGroup.Linux) && Target.Type != TargetRules.TargetType.Server)))  // @todo should servers on all platforms skip this?
				{
					DynamicallyLoadedModuleNames.Add("OpenGLDrv");
				}
			}
		}

		if (Target.Configuration != UnrealTargetConfiguration.Shipping)
		{
			PrivateIncludePathModuleNames.AddRange(new string[] { "ProfileVisualizer" });
		}

		if (Target.bBuildEditor == true)
		{
			PrivateIncludePathModuleNames.Add("TargetPlatform");
			DynamicallyLoadedModuleNames.Add("TargetPlatform");
		}
	}
}
