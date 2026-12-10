// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

// Thin launch module for Fuel.exe. The implementation lives in the FuelRuntime
// plugin (enabled via Fuel.Target.cs); this module only provides the entry point and reaches
// the plugin through IFuelRuntimeModule in FuelRuntimeAPI.
public class Fuel : ModuleRules
{
	public Fuel(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"FuelRuntimeAPI",
		});
	}
}
