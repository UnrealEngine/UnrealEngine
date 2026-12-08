// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnrealBuildTool;

public class Dawn : ModuleRules
{
	private readonly string DawnVersion = "Dawn";
	private readonly string EmdawnVersion = "emdawnwebgpu";
	protected readonly string[] DawnLibs =
	[
		"webgpu_dawn",

		// TODO: Confirm if all of the below
		// are needed.
		"dawn_common",
		"dawn_glfw",
		"dawn_native",
		"dawn_platform",
		"dawn_system_utils",
		"dawn_wgpu_utils",
		"dawn_test_utils",
		"dawn_wire",
		"dawn_common"
	];

	protected readonly string[] EmdawnLibs =
	[
		"libemdawnwebgpu_c",
		//"libdawn_common",
		//"libdawn_system_utils",
		//"libdawn_wgpu_utils",

		// Javascript libraries are expected to be in
		// "js" folder under lib directory.
		"library_webgpu_generated_struct_info.js",
		"library_webgpu_enum_tables.js",
		"library_webgpu_generated_sig_info.js",
		"library_webgpu.js",

		// Extern needs to be specified during link process
		"webgpu-externs.js"
	];

	protected static UnrealTargetPlatform[] SupportedPlatforms => 
	[
		UnrealTargetPlatform.Win64,
		UnrealTargetPlatform.Wasm
	];

	protected string DawnRootPath => Path.Combine(ModuleDirectory, DawnVersion);
	protected string EmdawnRootPath => Path.Combine(ModuleDirectory, EmdawnVersion);
	protected string RootPath => Target.Platform == UnrealTargetPlatform.Wasm ? EmdawnRootPath : DawnRootPath;

	protected string IncludePath => Path.Combine(RootPath, "include");
	protected string LibPath => Path.Combine(RootPath, "lib");

	protected List<string> Libs => Target.Platform == UnrealTargetPlatform.Wasm ? EmdawnLibs.ToList() : DawnLibs.ToList();

	public Dawn(ReadOnlyTargetRules Target) : base(Target)
	{
		if (SupportedPlatforms.Contains(Target.Platform))
		{
			string Platform = Target.Platform.ToString();
			string LibExt = ".a";

			if (Target.Platform == UnrealTargetPlatform.Win64)
			{
				Platform = "Win64";
				LibExt = ".lib";
			}

			string LibraryPath = Path.Combine(LibPath, Platform);
			foreach (string Lib in Libs)
			{
				bool bIsJSLib = Lib.EndsWith(".js", System.StringComparison.OrdinalIgnoreCase);
				string LibFilePath = bIsJSLib ? Path.Combine(LibraryPath, "js", Lib) : Path.Combine(LibraryPath, Lib + LibExt);
				PublicAdditionalLibraries.Add(LibFilePath);
			}

			PublicSystemIncludePaths.Add(IncludePath);

			if (Target.Platform.IsInGroup(UnrealPlatformGroup.Windows) || Target.Platform == UnrealTargetPlatform.Android
				|| Target.IsInPlatformGroup(UnrealPlatformGroup.Unix) || Target.Platform == UnrealTargetPlatform.Mac)
			{
				AddEngineThirdPartyPrivateStaticDependencies(Target, "Vulkan");
				PublicIncludePathModuleNames.Add("Vulkan");
			}
		}
	}
}
