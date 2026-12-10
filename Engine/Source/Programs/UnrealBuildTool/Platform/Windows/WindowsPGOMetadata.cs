// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

		internal static FileReference GetCompilerInfoFile(FileReference profileFile)
			=> new($"{profileFile.FullName}{CompilerInfoSuffix}");

		internal static FileReference GetLinkArgsFile(FileReference profileFile)
			=> new($"{profileFile.FullName}{LinkArgsSuffix}");

		internal static FileReference GetCompilerInfoFileForRead(FileReference profileFile)
			=> GetFileForRead(GetCompilerInfoFile(profileFile), LegacyCompilerInfoFileName);

		internal static FileReference GetLinkArgsFileForRead(FileReference profileFile)
			=> GetFileForRead(GetLinkArgsFile(profileFile), LegacyLinkArgsFileName);

		static FileReference GetFileForRead(FileReference sidecarFile, string legacyFileName)
		{
			FileReference legacyFile = FileReference.Combine(sidecarFile.Directory, legacyFileName);
			return FileReference.Exists(sidecarFile) || !FileReference.Exists(legacyFile) ? sidecarFile : legacyFile;
		}
	}
}
