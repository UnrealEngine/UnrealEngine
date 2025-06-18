// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using UnrealBuildTool;

public class gRPC : ModuleRules
{
	protected readonly string Version = "1.72.0";

	protected string LibraryPath
	{
		get
		{
			if (Target.IsInPlatformGroup(UnrealPlatformGroup.Unix))
			{
				return Path.Combine("lib", "Unix", Target.Architecture.LinuxName, "Release");
			}
			else if (Target.Platform == UnrealTargetPlatform.Mac)
			{
				return Path.Combine("lib", "Mac", "Release");
			}
			else if (Target.Platform == UnrealTargetPlatform.Win64)
			{
				return Path.Combine("lib", "Win64", Target.WindowsPlatform.Architecture.ToString().ToLowerInvariant(), "Release");
			}
			else
			{
				throw new BuildException("Platform {0} not supported.", Target.Platform);
			}
		}
	}

	protected string GetFullLibraryName(string Library)
	{
		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			return Library + ".lib";
		}
		return "lib" + Library + ".a";
	}

	public gRPC(ReadOnlyTargetRules Target) : base(Target)
	{
		Type = ModuleType.External;
		
		PublicDependencyModuleNames.AddRange([
				"abseil",
				"cares",
				"Re2",
				"zlib",
				"Protobuf"
		]);
		
		string VersionPath = Path.Combine(ModuleDirectory, Version);

		PublicSystemIncludePaths.Add(Path.Combine(VersionPath, "include"));

		var Libraries = new List<string>();
		Libraries.AddRange(new string[]
		{
			"address_sorting",
			"gpr",
			"grpc_authorization_provider",
			"grpc_plugin_support",
			"grpc_unsecure",
			"grpc",
			"grpc++_alts",
			"grpc++_error_details",
			"grpc++_unsecure",
			"grpc++",
			"upb_base_lib",
			"upb_json_lib",
			"upb_mem_lib",
			"upb_message_lib",
			"upb_mini_descriptor_lib",
			"upb_textformat_lib",
			"upb_wire_lib",
			"utf8_range_lib"
		});

		if (!Target.IsInPlatformGroup(UnrealPlatformGroup.Unix))
		{
			Libraries.AddRange(new string[]
			{
				"grpc++_reflection",
				"grpcpp_channelz"
			});
		}

		foreach (string Library in Libraries)
		{
			PublicAdditionalLibraries.Add(Path.Combine(VersionPath, LibraryPath, GetFullLibraryName(Library)));
		}
	}
}
