// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;
using System.IO;

public class ProtocGenUE : ModuleRules
{
	public ProtocGenUE(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.Add("Core");
		PrivateDependencyModuleNames.Add("Projects");

		// The "Protobuf" external module supplies the include path, libprotobuf, abseil, zlib,
		// utf8_range/utf8_validity and upb. It does NOT link the compiler library (libprotoc),
		// which a protoc plugin additionally needs, so we add libprotoc explicitly below.
		PrivateDependencyModuleNames.Add("Protobuf");

		// protobuf's generated headers and the compiler library use C++ exceptions.
		bEnableExceptions = true;

		// Locate the protobuf compiler library (libprotoc) alongside libprotobuf in the
		// ThirdParty tree. libprotoc depends on symbols in libprotobuf, so it must be listed
		// BEFORE libprotobuf for static link ordering on Unix-style linkers.
		string ProtobufVersion = "30.0";
		string ProtobufLibDir = Path.Combine(
			Target.UEThirdPartySourceDirectory, "Protobuf", ProtobufVersion, "lib");

		if (Target.IsInPlatformGroup(UnrealPlatformGroup.Unix))
		{
			PublicAdditionalLibraries.Add(Path.Combine(
				ProtobufLibDir, "Unix", Target.Architecture.LinuxName, "Release", "libprotoc.a"));
		}
		else if (Target.Platform == UnrealTargetPlatform.Mac)
		{
			PublicAdditionalLibraries.Add(Path.Combine(
				ProtobufLibDir, "Mac", "Release", "libprotoc.a"));
		}
		else if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			string ArchLibDir = Target.Architecture.WindowsLibDir;
			if (Target.WindowsPlatform.Compiler.IsClang())
			{
				ArchLibDir = $"{ArchLibDir}-clang";
			}
			PublicAdditionalLibraries.Add(Path.Combine(
				ProtobufLibDir, "Win64", ArchLibDir, "Release", "libprotoc.lib"));
		}
	}
}
