// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;
using UnrealBuildTool;

public class DX12 : ModuleRules
{
	public DX12(ReadOnlyTargetRules Target) : base(Target)
	{
		Type = ModuleType.External;

		if (Target.Platform.IsInGroup(UnrealPlatformGroup.Windows))
		{
			PublicDependencyModuleNames.Add("DirectX");
			PublicDependencyModuleNames.Add("AgilitySDK");

			PublicSystemLibraries.AddRange(new string[]
			{
				"dxgi.lib",
				"d3d12.lib",
				"dxguid.lib",
			});

			// D3DX12 extensions, mainly the residency helper from DirectX-Graphics-Samples
			PublicSystemIncludePaths.Add(Path.Combine(Target.UEThirdPartySourceDirectory, "Windows", "D3DX12", "include"));
		}
	}
}
