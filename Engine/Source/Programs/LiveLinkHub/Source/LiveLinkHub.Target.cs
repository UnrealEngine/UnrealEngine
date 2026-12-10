// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using UnrealBuildTool;


[SupportedPlatforms(UnrealPlatformClass.Desktop)]
public class LiveLinkHubTarget : TargetRules
{
	// Restrict OptedInModulePlatforms to the current Target.Platform.
	// Used during staging, which otherwise fails in TargetPlatform-related restricted
	// subdirectories (Engine/Binaries/Win64/{Android,IOS,Linux,LinuxArm64,...}).
	[CommandLine("-SingleModulePlatform")]
	public bool bSingleModulePlatform = false;

	// Whether to enable building MetaHuman LiveLink plugin.
	[CommandLine("-EnableMetaHumanLiveLinkPlugin=")]
	public bool bEnableMetaHumanLiveLinkPlugin = true;

	public LiveLinkHubTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Editor;
		bExplicitTargetForType = true;
		bGenerateProgramProject = true;

		SolutionDirectory = "Programs/LiveLink";
		LaunchModuleName = "LiveLinkHubLauncher";

		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		
		MacPlatform.bForceTargetNameAsExeName = true;
		
		// These plugins are required for running LiveLinkHub. 
		// They may be a direct dependency or a dependency of another plugin.
		EnablePlugins.AddRange(new string[]
		{
			"ACLPlugin",
			"AudioCaptureTimecodeProvider",
			"LiveLink",
			"LiveLinkHub",
			"PluginBrowser",
			"LiveLinkCamera",
			"LiveLinkLens",
			"LensComponent",
			"LiveLinkInputDevice",
			"ContentBrowserAssetDataSource",
			"ProceduralMeshComponent",
			"PropertyAccessEditor",
			"PythonScriptPlugin",
			"UdpMessaging",
			"MessageBusTester",
			"CameraCalibrationCore",
			"AppleARKitFaceSupport",
			"XInputDevice",

			// Live Link Hub Default Devices
			"LiveLinkDevice",
			"LiveLinkUnrealDevice",
			"LiveLinkKiProDevice",
			"LiveLinkSoundDevice",
			"LiveLinkOBSDevice",

			"LiveLinkOpenVR",
			"LiveLinkOpenTrackIO",

			"CaptureManagerApp",
			"CaptureManagerDevices",
			"MediaIOFramework",
			"MediaFrameworkUtilities",
			"AjaMedia",
			"BlackmagicMedia",
			"NDIMedia",

			// Required so the DDC fill can compile legacy Cascade-based engine content
			// (e.g. /Engine/ArtTools/RenderToTexture). Without CascadeRuntime, SpawnEmitterAttached
			// nodes fail to import and the Blueprint compile fails in the LLH DDC step.
			"Cascade",

			// Agent access over MCP: execute_python comes from EditorToolset; advertised toolsets are filtered in DefaultGame.ini.
			"ModelContextProtocol",
			"ToolsetRegistry",
			"EditorToolset",

		});

		if (bEnableMetaHumanLiveLinkPlugin)
		{
			EnablePlugins.AddRange(new string[]
			{
				"MetaHumanLiveLink",
				"WmfMedia",
				"AvfMedia",
				"StreamingADA"
			});
		}

		if (bSingleModulePlatform)
		{
			// Necessary for staging, but avoided otherwise because it dirties
			// Definitions.CookedEditor.h and triggers rebuilds (incl. UnrealEditor).
			OptedInModulePlatforms = new UnrealTargetPlatform[] { Target.Platform };
		}

		bAllowEnginePluginsEnabledByDefault = false;

		// Based loosely on the VCProject.cs logic to construct NMakePath.
		string BaseExeName = "LiveLinkHub";
		OutputFile = "Binaries/" + Platform.ToString() + "/" + BaseExeName;
		if (Configuration != UndecoratedConfiguration)
		{
			OutputFile += "-" + Platform.ToString() + "-" + Configuration.ToString();
		}
		if (Platform == UnrealTargetPlatform.Win64)
		{
			OutputFile += ".exe";
		}
	}
}
