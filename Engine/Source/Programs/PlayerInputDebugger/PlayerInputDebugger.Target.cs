// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

[SupportedPlatforms("Win64", "Mac", "Linux")]
public class PlayerInputDebuggerTarget : TargetRules
{
	public PlayerInputDebuggerTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Program;
		LinkType = TargetLinkType.Monolithic;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;

		// The plugin's editor module already owns the "PlayerInputDebugger"
		// module name, so the program's launch module carries a suffix.
		LaunchModuleName = "PlayerInputDebuggerLaunch";

		// UdpMessaging provides the network transport; PlayerInputDebugger
		// provides the protocol structs and the shared debugger UI.
		AdditionalPlugins.Add("UdpMessaging");
		AdditionalPlugins.Add("PlayerInputDebugger");

		bCompileAgainstEngine = false;
		bCompileAgainstCoreUObject = true;
		bCompileWithPluginSupport = true;
		bIncludePluginsForTargetPlatforms = false;

		// StandaloneRenderer and friends are Developer modules.
		bBuildDeveloperTools = true;

		// Devkit enumeration for the Add Device dropdown needs the per-platform
		// target platform modules (PS5, XSX, ...) compiled in, like UnrealFrontend.
		bForceBuildTargetPlatforms = true;

		bHasExports = false;
		bLegalToDistributeBinary = true;
	}
}
