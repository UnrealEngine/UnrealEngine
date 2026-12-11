// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using UnrealBuildTool;

// zmij, shortest float and double to decimal conversion: https://github.com/vitaut/zmij
// Upstream is one header and one source file. The source is compiled by the module that uses it.
public class zmij : ModuleRules
{
	public const string Version = "1.2";

	public zmij(ReadOnlyTargetRules Target) : base(Target)
	{
		Type = ModuleType.External;

		PublicSystemIncludePaths.Add(Path.Combine(ModuleDirectory, Version, "include"));
		PublicSystemIncludePaths.Add(Path.Combine(ModuleDirectory, Version, "src"));
	}
}
