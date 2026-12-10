// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class PlayCheckScene : ModuleRules
{
	public PlayCheckScene(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		IWYUSupport = IWYUSupport.Full;

		// Runs on dedicated servers and cooked clients as well as the editor, so it must stay free of the
		// capture module (Win64, non-server only), of ToolsetRegistry (Win64 only) and of editor code.
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Json",
				// FJsonObjectConverter: the console commands' files and JSON Lines are written from the same structs the tools return.
				"JsonUtilities",
				// UBodySetupCore::GetCollisionTraceFlag: the ground probe sweeps only bodies of simple collision.
				"PhysicsCore",
			}
		);

		// An actor's Iris handle: the id the server and every client share, so CompareWorlds can match one actor across worlds.
		SetupIrisSupport(Target);
	}
}
