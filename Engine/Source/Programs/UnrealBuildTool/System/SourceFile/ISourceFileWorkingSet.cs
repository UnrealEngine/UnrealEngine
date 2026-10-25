// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Defines an interface which allows querying the working set. Files which are in the working set are excluded from unity builds, to improve iterative compile times.
	/// </summary>
	public interface ISourceFileWorkingSet : IDisposable
	{
		/// <summary>
		/// Checks if the given file is part of the working set
		/// </summary>
		/// <param name="file">File to check</param>
		/// <returns>True if the file is part of the working set, false otherwise</returns>
		abstract bool Contains(FileItem file);

		/// <summary>
		/// Checks if the given file is part of the working set
		/// </summary>
		/// <param name="file">File to check</param>
		/// <returns>True if the file is part of the working set, false otherwise</returns>
		bool Contains(FileReference file) => Contains(FileItem.GetItemByFileReference(file));
	}
}
