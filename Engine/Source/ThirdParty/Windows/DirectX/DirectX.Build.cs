// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.IO;
using UnrealBuildTool;

public class DirectX : ModuleRules
{
	[Obsolete("The bundled DirectX SDK has been removed; headers and import libraries come from the Windows SDK")]
	public static string GetDir(ReadOnlyTargetRules Target)
	{
		return Path.Combine(Target.UEThirdPartySourceDirectory, "Windows", "DirectX");
	}

	[Obsolete("The bundled DirectX headers have been removed; include Windows SDK headers instead")]
	public static string GetIncludeDir(ReadOnlyTargetRules Target)
	{
		return Path.Combine(GetDir(Target), "include");
	}

	[Obsolete("The bundled DirectX import libraries have been removed; link Windows SDK libraries by name via PublicSystemLibraries instead")]
	public static string GetLibDir(ReadOnlyTargetRules Target)
	{
		return Path.Combine(GetDir(Target), "Lib", Target.Architecture.WindowsLibDir) + "/";
	}

	[Obsolete("Replace with Target.WindowsPlatform.DirectXDllDir")]
	public static string GetDllDir(ReadOnlyTargetRules Target)
	{
		return Path.Combine(Target.RelativeEnginePath, "Binaries", "ThirdParty", "Windows", "DirectX", Target.Architecture.WindowsLibDir) + "/";
	}

	public DirectX(ReadOnlyTargetRules Target) : base(Target)
	{
		Type = ModuleType.External;
	}
}
