// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using UnrealBuildTool;

// fast_float, header-only decimal to float conversion: https://github.com/fastfloat/fast_float
public class fast_float : ModuleRules
{
	public const string Version = "9.0.0";

	public fast_float(ReadOnlyTargetRules Target) : base(Target)
	{
		Type = ModuleType.External;

		PublicSystemIncludePaths.Add(Path.Combine(ModuleDirectory, Version, "include"));
	}
}
