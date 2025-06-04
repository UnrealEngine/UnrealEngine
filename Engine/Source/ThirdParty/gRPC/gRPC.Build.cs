// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using UnrealBuildTool;
using System.IO;

public class gRPC : ModuleRules
{
	protected readonly string Version = "1.72.0";
	
	protected string[] Libraries = [
        "address_sorting",
        "gpr",
        "grpc_authorization_provider",
        "grpc_plugin_support",
        "grpc_unsecure",
        "grpc",
        "grpc++_alts",
        "grpc++_error_details",
        "grpc++_reflection",
        "grpc++_unsecure",
        "grpc++",
        "grpcpp_channelz",
        "upb_base_lib",
        "upb_json_lib",
        "upb_mem_lib",
        "upb_message_lib",
        "upb_mini_descriptor_lib",
        "upb_textformat_lib",
        "upb_wire_lib",
        "utf8_range_lib",
	];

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
		
		if (Target.IsInPlatformGroup(UnrealPlatformGroup.Unix))
		{
			string LibraryPath = Path.Combine(VersionPath, "lib", "Unix", Target.Architecture.LinuxName, "Release");
			foreach (string Library in Libraries)
			{
				PublicAdditionalLibraries.Add(Path.Combine(LibraryPath, "lib" + Library + ".a"));
			}
		}
		else if (Target.Platform == UnrealTargetPlatform.Mac)
		{
			string LibraryPath = Path.Combine(VersionPath, "lib", "Mac", "arm64", "Release");
			foreach (string Library in Libraries)
			{
				PublicAdditionalLibraries.Add(Path.Combine(LibraryPath, "lib" + Library + ".a"));
			}
		}
		else if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			string LibraryPath = Path.Combine(VersionPath, "lib", "Win64", Target.WindowsPlatform.Architecture.ToString().ToLowerInvariant(), "Release");
			foreach (string Library in Libraries)
			{
				PublicAdditionalLibraries.Add(Path.Combine(LibraryPath, Library + ".lib"));
			}
		}
		else
		{
			throw new BuildException("Platform {0} not supported.", Target.Platform);
		}
	}
}
