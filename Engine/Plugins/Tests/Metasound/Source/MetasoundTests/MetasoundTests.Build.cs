// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class MetasoundTests : ModuleRules
{
	public MetasoundTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				// Public because MetasoundNodeTestHarness.h exposes MetaSound operator and vertex types.
				"MetasoundGraphCore"
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"CoreUObject",
				"SignalProcessing",
				"AudioTestHelper",
				// Private: only the module's private code uses the frontend registry (data type registry, node class registration).
				"MetasoundFrontend",
				"MetasoundEngine",
				// Registration-only dependency: makes the native standard node classes available so CreateNativeNode can
				// resolve them. No symbols are referenced directly, so do not remove it in an unused-dependency pass.
				"MetasoundStandardNodes"
			}
		);
	}
}
