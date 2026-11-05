// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class WasmDeviceProfileSelector : ModuleRules
	{
		public WasmDeviceProfileSelector(ReadOnlyTargetRules Target) : base(Target)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"Engine",
				}
			);
		}
	}
}
