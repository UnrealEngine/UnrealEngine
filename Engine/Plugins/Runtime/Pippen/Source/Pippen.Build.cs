// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using UnrealBuildTool;

public class Pippen : ModuleRules
{
	// Sdk directory of the base plugin (headers + desktop/mobile libs). Console
	// platform extensions (Pippen_PS5 etc.) link their own libs from their own
	// platform extension's Sdk directory instead.
	protected string SdkDirectory { get => Path.Combine(ModuleDirectory, "..", "Sdk"); }
	protected string LibDirectory { get => Path.Combine(SdkDirectory, "lib"); }

	public Pippen(ReadOnlyTargetRules Target) : base(Target)
	{
		Type = ModuleType.External;

		ShortName = "Pippen";

		PublicIncludePaths.Add(Path.Combine(SdkDirectory, "include"));

		// Libraries are produced by the BuildForUE scripts in Sdk/BuildForUE
		// (see the per-platform subdirectories there); consoles have their own
		// scripts under Engine/Platforms/<Platform>/Plugins/Runtime/Pippen.
		if (Target.IsInPlatformGroup(UnrealPlatformGroup.Windows))
		{
			PublicAdditionalLibraries.Add(Path.Combine(LibDirectory, "Win64",
				Target.Architecture == UnrealArch.Arm64 ? "arm64" : string.Empty,
				"Release", "pippen_apply.lib"));
		}
		else if (Target.IsInPlatformGroup(UnrealPlatformGroup.Android))
		{
			// UBT filters these per architecture via the ARM64/x64 path segments.
			PublicAdditionalLibraries.Add(Path.Combine(LibDirectory, "Android", "ARM64", "Release", "libpippen_apply.a"));
			PublicAdditionalLibraries.Add(Path.Combine(LibDirectory, "Android", "x64", "Release", "libpippen_apply.a"));
		}
		else if (Target.IsInPlatformGroup(UnrealPlatformGroup.Unix))
		{
			PublicAdditionalLibraries.Add(Path.Combine(LibDirectory, "Unix",
				Target.Architecture.LinuxName, "Release", "libpippen_apply.a"));
		}
		else if (Target.Platform == UnrealTargetPlatform.Mac)
		{
			// Universal (arm64 + x86_64) binary produced by BuildForMac.command.
			PublicAdditionalLibraries.Add(Path.Combine(LibDirectory, "Mac", "Release", "libpippen_apply.a"));
		}
		else if (Target.IsInPlatformGroup(UnrealPlatformGroup.IOS))
		{
			// Device (arm64) and simulator (iossimulator, also arm64) flavors from
			// BuildForIOS.command. UBT's IOSSimulator architecture is arm64-only.
			PublicAdditionalLibraries.Add(Path.Combine(LibDirectory, "IOS",
				Target.Architecture == UnrealArch.IOSSimulator ? "iossimulator" : "arm64",
				"Release", "libpippen_apply.a"));
		}

		// pippen_apply compiles against OpenSSL and Oodle headers but does not
		// link them itself (static library) -- the engine modules supply the
		// libraries at final link on every platform.
		AddEngineThirdPartyPrivateStaticDependencies(Target, "OpenSSL");

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"OodleDataCompression"
		});
	}
}
