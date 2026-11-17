// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

// zstd source, compiled into Core by Core/Private/Compression/ZstdLib.c. The zstd module links vcpkg's prebuilt library instead.
public class zstd157 : ModuleRules
{
	readonly string Version = "1.5.7";

	public zstd157(ReadOnlyTargetRules Target) : base(Target)
	{
		Type = ModuleType.External;

		PublicSystemIncludePaths.Add(Path.Combine(ModuleDirectory, Version, "lib"));
		PublicSystemIncludePaths.Add(Path.Combine(ModuleDirectory, Version, "UE"));
	}
}
