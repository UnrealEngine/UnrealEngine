// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using UnrealBuildTool;

public class UbaController : ModuleRules
{
	public UbaController(ReadOnlyTargetRules TargetRules) : base(TargetRules)
	{
		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"DistributedBuildInterface",
			"Projects",
			"RenderCore",
			"TargetPlatform",
			"Horde",
			"HTTP",
			"Sockets",
			"UbaCoordinatorHorde",
			"Json"
		});

		string UbaSourcePath = Path.Combine(EngineDirectory, "Source", "Programs", "UnrealBuildAccelerator", "Source");

		PublicIncludePaths.Add(UbaSourcePath);
		PublicIncludePaths.Add(Path.Combine(UbaSourcePath, "Core", "Public"));
		PublicIncludePaths.Add(Path.Combine(UbaSourcePath, "Common", "Public"));
		PublicIncludePaths.Add(Path.Combine(UbaSourcePath, "Host", "Public"));

		string UbaBinariesPath = Path.Combine(EngineDirectory, "Binaries", Target.Platform.ToString(), "UnrealBuildAccelerator");
		
		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			UbaBinariesPath = Path.Combine(UbaBinariesPath, TargetRules.Architecture.WindowsLibDir);
			
			PublicAdditionalLibraries.Add(Path.Combine(UbaBinariesPath, "UbaHost.lib"));
			PrivateRuntimeLibraryPaths.Add(Path.Combine(ModuleDirectory, "lib"));

			PublicDelayLoadDLLs.Add("UbaHost.dll");
			RuntimeDependencies.Add(Path.Combine(UbaBinariesPath, "UbaHost.dll"));
			RuntimeDependencies.Add(Path.Combine(UbaBinariesPath, "UbaDetours.dll"));
			RuntimeDependencies.Add(Path.Combine(UbaBinariesPath, "UbaAgent.exe"));

			// Used by remote agents running through Wine. Only exists for x64.
			// if (Target.Architecture == UnrealArch.X64)
			// {
			// 	RuntimeDependencies.Add(Path.Combine(UbaBinariesPath, "UbaWine.dll.so"));
			// }

			// Only for windows atm
			RuntimeDependencies.Add(Path.Combine(UbaBinariesPath, "UbaHost.toml"));
			RuntimeDependencies.Add(Path.Combine(UbaBinariesPath, "UbaAgent.toml"));
		}
		else if (Target.Platform == UnrealTargetPlatform.Mac)
		{
			PublicDelayLoadDLLs.Add(Path.Combine(UbaBinariesPath, "libUbaHost.dylib"));
			RuntimeDependencies.Add(Path.Combine(UbaBinariesPath, "libUbaHost.dylib"));
			RuntimeDependencies.Add(Path.Combine(UbaBinariesPath, "libUbaDetours.dylib"));
			RuntimeDependencies.Add(Path.Combine(UbaBinariesPath, "UbaAgent"));
		}
		else if (Target.Platform == UnrealTargetPlatform.Linux)
		{
			RuntimeDependencies.Add(Path.Combine(UbaBinariesPath, "libUbaHost.so"));
			RuntimeDependencies.Add(Path.Combine(UbaBinariesPath, "libUbaDetours.so"));
			RuntimeDependencies.Add(Path.Combine(UbaBinariesPath, "UbaAgent"));
		}
	}
}
