// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class PlayerInputDebuggerLaunch : ModuleRules
{
	public PlayerInputDebuggerLaunch(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicIncludePathModuleNames.Add("Launch");

		// The connected-client log uses OutputLog's SDeviceOutputLog, a private
		// header (same approach as NintendoInputSender). The matching define keeps
		// our view of the class layout in step with how the OutputLog module
		// compiled it (its target-platform members are guarded by this).
		PrivateDefinitions.Add("OUTPUTLOG_HAS_TARGET_PLATFORMS=1");
		PrivateIncludePaths.Add("Developer/OutputLog/Private");

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"ApplicationCore",
				"Core",
				"MainLoop",
				"CoreUObject",
				"DesktopPlatform",
				"InputCore",
				"Messaging",
				"MessagingCommon",
				"OutputLog",
				"PlayerInputDebuggerMessages",
				"PlayerInputDebuggerUI",
				"Projects",
				"Slate",
				"SlateCore",
				"StandaloneRenderer",
				"TargetDeviceServices",
				"TargetPlatform",
				"UdpMessaging",
				// Not used directly: OutputLog resolves it at runtime when it
				// registers its tab spawners, so the monolithic build must link it.
				"WorkspaceMenuStructure",
			});
	}
}
