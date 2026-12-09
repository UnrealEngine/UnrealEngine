// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
using UnrealBuildTool;
using System.IO;
using EpicGames.Core;

namespace UnrealBuildTool.Rules
{
	public class ElectraPlayerRuntime: ModuleRules
	{
		public ElectraPlayerRuntime(ReadOnlyTargetRules Target) : base(Target)
		{
			//
			// Common setup...
			//
			bLegalToDistributeObjectCode = true;
			IWYUSupport = IWYUSupport.None;

			bRequiresPlatformSDK = true;

            // Currently experimental only.
            bool bEnableBandwidthAllocator = true;

			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"Core",
					"RHI",
					"RenderCore",
					"Json",
					"MediaUtils",
					"Media",
					"ElectraBase",
					"ElectraSamples",
					"ElectraCodecFactory",
					"ElectraDecoders",
					"ElectraHTTPStream",
					"ElectraCDM",
					"ElectraSubtitles",
					"MP4Utilities",
					"MP4Boxes",
					"XmlParser",
					"AudioUpmixer",
					"HTTP"
				});
			if (Target.bCompileAgainstEngine)
			{
				// Added to allow debug rendering if used in UE context
				PrivateDependencyModuleNames.Add("Engine");
			}

			PrivateIncludePaths.AddRange(
				new string[] {
					"ElectraPlayerRuntime/Private/Runtime",
				});

            if (bEnableBandwidthAllocator)
            {
			    PrivateDefinitions.Add("ELECTRA_ENABLE_BANDWIDTH_ALLOCATOR=1");
			    PrivateDependencyModuleNames.AddRange(
				    new string[] {
                        "DownlinkBandwidthAllocator",
                        "DownlinkBandwidthMeasurementTool"
				});
            }

			//
			// Common platform setup...
			//
			if (Target.Platform.IsInGroup(UnrealPlatformGroup.Windows))
			{
				PrivateDefinitions.Add("_CRT_SECURE_NO_WARNINGS=1");

				PrivateDependencyModuleNames.AddAll("D3D11RHI", "D3D12RHI");
				AddEngineThirdPartyPrivateStaticDependencies(Target, "DX11", "DX12");

				PrivateDefinitions.Add("ELECTRA_HAVE_DX11");	// video decoding for DX11 enabled (Win8+)

				PublicSystemLibraries.AddRange(new string[] {
					"strmiids.lib",
					"legacy_stdio_definitions.lib",
					"Dxva2.lib",
				});

				// Delay-load all MF DLLs to be able to check Windows version for compatibility in `StartupModule` before loading them manually
				PublicSystemLibraries.Add("mfplat.lib");
				PublicDelayLoadDLLs.Add("mfplat.dll");
				PublicSystemLibraries.Add("mfuuid.lib");

				PublicIncludePaths.Add("$(ModuleDir)/Public/Windows");
			}
			else if (Target.IsInPlatformGroup(UnrealPlatformGroup.Apple))
			{
				PrivateDependencyModuleNames.Add("MetalRHI");
				PublicFrameworks.AddRange(
				new string[] {
								"CoreMedia",
								"CoreVideo",
								"AVFoundation",
								"AudioToolbox",
								"VideoToolbox",
								"QuartzCore"
				});

				PublicIncludePaths.Add("$(ModuleDir)/Public/Apple");
        		if (Target.Platform == UnrealTargetPlatform.IOS)
                {
    			    PrivateDefinitions.Add("ELECTRA_DISABLE_AUDIO_CHANNEL_UPMIXER=1");
                }
			}
			else if (Target.IsInPlatformGroup(UnrealPlatformGroup.Android) )
			{
				PublicIncludePaths.Add("$(ModuleDir)/Public/Android");
			    PrivateDefinitions.Add("ELECTRA_DISABLE_AUDIO_CHANNEL_UPMIXER=1");
			}
			else if (Target.IsInPlatformGroup(UnrealPlatformGroup.Unix) )
			{
				PublicIncludePaths.Add("$(ModuleDir)/Public/Linux");

				AddEngineThirdPartyPrivateStaticDependencies(Target, "libav");
			}
		}
	}
}
