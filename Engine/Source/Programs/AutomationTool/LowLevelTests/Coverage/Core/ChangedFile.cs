// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Generic;

namespace LowLevelTests.Coverage.Core
{
	/// <summary>One file's worth of diffed line numbers to check, plus whether it was newly added.</summary>
	public sealed class ChangedFile
	{
		public string DepotFile;
		public string LocalPath;
		public bool IsNewFile;
		public SortedSet<int> ChangedLines;

		public ChangedFile(string DepotFile, string LocalPath, bool IsNewFile, SortedSet<int> ChangedLines)
		{
			this.DepotFile = DepotFile;
			this.LocalPath = LocalPath;
			this.IsNewFile = IsNewFile;
			this.ChangedLines = ChangedLines;
		}
	}
}
