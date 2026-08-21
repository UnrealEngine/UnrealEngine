// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;

namespace UnrealBuildTool
{
	/// <summary>
	/// Paths for metadata stored alongside a Windows PGO profile.
	/// </summary>
	internal static class WindowsPGOMetadata
	{
		const string CompilerInfoSuffix = ".compiler-info.txt";
		const string LinkArgsSuffix = ".link-args.txt";
		const string LegacyCompilerInfoFileName = "PGOProfileCompilerInfo.txt";
		const string LegacyLinkArgsFileName = "PGOProfileLinkArgs.txt";

		internal static FileReference GetCompilerInfoFile(FileReference ProfileFile)
			=> new($"{ProfileFile.FullName}{CompilerInfoSuffix}");

		internal static FileReference GetLinkArgsFile(FileReference ProfileFile)
			=> new($"{ProfileFile.FullName}{LinkArgsSuffix}");

		internal static FileReference GetCompilerInfoFileForRead(FileReference ProfileFile)
			=> GetFileForRead(GetCompilerInfoFile(ProfileFile), LegacyCompilerInfoFileName);

		internal static FileReference GetLinkArgsFileForRead(FileReference ProfileFile)
			=> GetFileForRead(GetLinkArgsFile(ProfileFile), LegacyLinkArgsFileName);

		static FileReference GetFileForRead(FileReference SidecarFile, string LegacyFileName)
		{
			FileReference LegacyFile = FileReference.Combine(SidecarFile.Directory, LegacyFileName);
			return FileReference.Exists(SidecarFile) || !FileReference.Exists(LegacyFile) ? SidecarFile : LegacyFile;
		}
	}
}
