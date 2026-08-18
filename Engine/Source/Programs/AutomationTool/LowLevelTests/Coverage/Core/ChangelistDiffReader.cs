// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using AutomationTool;
using Microsoft.Extensions.Logging;

namespace LowLevelTests.Coverage.Core
{
	/// <summary>Uses P4 to enumerate a changelist's C++ files and which lines in each are new or changed.</summary>
	public static class ChangelistDiffReader
	{
		public static List<ChangedFile> GetChangedFiles(int ChangelistNumber, string[] SourceExtensions, ILogger Logger)
		{
			List<ChangedFile> Result = new List<ChangedFile>();

			if (!CommandUtils.P4.DescribeChangelist(ChangelistNumber, out P4Connection.DescribeRecord Describe, AllowSpew: false))
			{
				Logger.LogError("Could not describe CL {CL} - is it a valid pending or submitted changelist on this workspace?", ChangelistNumber);
				return Result;
			}

			// Diffing against "have" is only correct while pending; once submitted, "have" includes this
			// CL and a plain diff goes empty. Need Pending to pin submitted CLs to their own revisions.
			if (!CommandUtils.P4.ChangeExists(ChangelistNumber, out bool Pending, AllowSpew: false))
			{
				Logger.LogError("Could not determine whether CL {CL} is pending or submitted.", ChangelistNumber);
				return Result;
			}

			foreach (P4Connection.DescribeRecord.DescribeFile File in Describe.Files)
			{
				string Extension = Path.GetExtension(File.File);
				if (!SourceExtensions.Contains(Extension, StringComparer.OrdinalIgnoreCase))
				{
					continue;
				}

				// Deleted files have nothing to check.
				if (string.Equals(File.ChangeType, "delete", StringComparison.OrdinalIgnoreCase) ||
					string.Equals(File.ChangeType, "move/delete", StringComparison.OrdinalIgnoreCase))
				{
					continue;
				}

				P4WhereRecord[] WhereRecords = CommandUtils.P4.Where(File.File, AllowSpew: false);
				if (WhereRecords == null || WhereRecords.Length == 0 || string.IsNullOrEmpty(WhereRecords[0].Path))
				{
					Logger.LogWarning("Could not resolve a local path for {DepotFile}; skipping.", File.File);
					continue;
				}

				string LocalPath = WhereRecords[0].Path;
				if (!System.IO.File.Exists(LocalPath))
				{
					Logger.LogWarning("Local file not found, skipping: {LocalPath}", LocalPath);
					continue;
				}

				bool IsNewFile = string.Equals(File.ChangeType, "add", StringComparison.OrdinalIgnoreCase) ||
					string.Equals(File.ChangeType, "branch", StringComparison.OrdinalIgnoreCase) ||
					string.Equals(File.ChangeType, "move/add", StringComparison.OrdinalIgnoreCase);

				SortedSet<int> ChangedLines;
				if (IsNewFile)
				{
					int LineCount = System.IO.File.ReadLines(LocalPath).Count();
					ChangedLines = new SortedSet<int>(Enumerable.Range(1, Math.Max(LineCount, 0)));
				}
				else if (Pending)
				{
					// Pending: local file is opened against its base revision, so a plain diff (no @ pin)
					// already compares against the right base.
					ChangedLines = DiffUtils.GetChangedLinesFromDiff(LocalPath, null, Logger);
					if (ChangedLines.Count == 0)
					{
						// No textual change (e.g. reopen, type-only edit) - nothing to check.
						continue;
					}
				}
				else
				{
					// Submitted: diff depot pre/post revisions directly, since "have" already includes
					// this CL and a local-file diff would go empty.
					ChangedLines = DiffUtils.GetChangedLinesFromDiff2(File.File, File.Revision - 1, File.Revision, Logger);
					if (ChangedLines.Count == 0)
					{
						continue;
					}
				}

				Result.Add(new ChangedFile(File.File, LocalPath, IsNewFile, ChangedLines));
			}

			return Result;
		}
	}
}
