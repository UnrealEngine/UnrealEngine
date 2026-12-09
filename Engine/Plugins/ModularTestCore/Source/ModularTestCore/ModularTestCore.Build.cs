// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class ModularTestCore : ModuleRules
{
	public ModularTestCore(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// Every module that declares MTF tests depends on this one, so it must stay Core-only.
		PublicDependencyModuleNames.Add("Core");
	}
}
