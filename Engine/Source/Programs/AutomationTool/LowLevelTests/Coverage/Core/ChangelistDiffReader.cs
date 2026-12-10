// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

			ChangeInfo Change;
			try
			{
				Change = CommandUtils.SourceControl.GetChange(SourceRevision.AtChange(ChangelistNumber));
			}
			catch (AutomationException)
			{
				Logger.LogError("Could not describe CL {CL} - is it a valid pending or submitted changelist on this workspace?", ChangelistNumber);
				return Result;
			}

			// Diffing against "have" is only correct while pending; once submitted, "have" includes this
			// CL and a plain diff goes empty. Need Pending to pin submitted CLs to their own revisions.
			// Lore has no pending changes: a revision is always submitted.
			bool Pending = false;
			if (!CommandUtils.LoreEnabled && !CommandUtils.P4.ChangeExists(ChangelistNumber, out Pending, AllowSpew: false))
			{
				Logger.LogError("Could not determine whether CL {CL} is pending or submitted.", ChangelistNumber);
				return Result;
			}

			foreach (ChangeFile File in Change.Files)
			{
				string Extension = Path.GetExtension(File.Path);
				if (!SourceExtensions.Contains(Extension, StringComparer.OrdinalIgnoreCase))
				{
					continue;
				}

				// Deleted files have nothing to check.
				if (File.Action == ChangeAction.Delete)
				{
					continue;
				}

				string LocalPath;
				if (CommandUtils.LoreEnabled)
				{
					LocalPath = CommandUtils.CombinePaths(CommandUtils.CmdEnv.LocalRoot, File.Path.Substring(CommandUtils.CurrentDepotBranch.Length + 1));
				}
				else
				{
					P4WhereRecord[] WhereRecords = CommandUtils.P4.Where(File.Path, AllowSpew: false);
					if (WhereRecords == null || WhereRecords.Length == 0 || string.IsNullOrEmpty(WhereRecords[0].Path))
					{
						Logger.LogWarning("Could not resolve a local path for {DepotFile}; skipping.", File.Path);
						continue;
					}

					LocalPath = WhereRecords[0].Path;
				}

				if (!System.IO.File.Exists(LocalPath))
				{
					Logger.LogWarning("Local file not found, skipping: {LocalPath}", LocalPath);
					continue;
				}

				bool IsNewFile = File.Action is ChangeAction.Add or ChangeAction.Move;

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
					// Submitted: diff the depot file before and after this CL directly, since "have" already
					// includes this CL and a local-file diff would go empty.
					ChangedLines = DiffUtils.GetChangedLinesFromDiff2(File.Path, ChangelistNumber - 1, ChangelistNumber, Logger);
					if (ChangedLines.Count == 0)
					{
						continue;
					}
				}

				Result.Add(new ChangedFile(File.Path, LocalPath, IsNewFile, ChangedLines));
			}

			return Result;
		}
	}
}
