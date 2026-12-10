// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;

namespace UnrealBuildTool
{
	/// <summary>
	/// Class that stores info about aliased file.
	/// </summary>
	struct AliasedFile : IComparable<AliasedFile>
	{
		public AliasedFile(FileReference location, string fileSystemPath, string projectPath)
		{
			Location = location;
			FileSystemPath = fileSystemPath;
			ProjectPath = projectPath;
		}

		public int CompareTo(AliasedFile other) => String.CompareOrdinal(Location.FullName, other.Location.FullName);

		// Full location on disk.
		public readonly FileReference Location;

		// File system path.
		public readonly string FileSystemPath;

		// Project path.
		public readonly string ProjectPath;
	}
}
