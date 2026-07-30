// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class DX11 : ModuleRules
{
	public DX11(ReadOnlyTargetRules Target) : base(Target)
	{
		Type = ModuleType.External;

		if (Target.IsInPlatformGroup(UnrealPlatformGroup.Windows))
		{
			PublicDependencyModuleNames.Add("DirectX");

			PublicSystemLibraries.AddRange(new string[]
			{
				"dxgi.lib",
				"d3d11.lib",
				"dxguid.lib",
				// do not add d3dcompiler to the list - the engine must explicitly load
				// the bundled compiler library to make shader compilation repeatable
			});

			PublicDelayLoadDLLs.Add("d3d11.dll");
		}
	}
}

