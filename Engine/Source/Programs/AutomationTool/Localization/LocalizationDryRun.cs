// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using Microsoft.Extensions.Logging;
using static AutomationTool.CommandUtils;

namespace EpicGames.Localization
{
	/// <summary>
	/// The files a localization dry run (-DryRun) writes in place of the real ones: &lt;Name&gt;_dryrun.&lt;ext&gt; beside each,
	/// which later steps read instead, so a dry run of several steps feeds each what the previous one produced while
	/// changing no real file. Mirrors UE::Localization::FileUtil, which the commandlets use for the same files.
	/// </summary>
	public static class LocalizationDryRun
	{
		/// <summary>The suffix a dry run gives the files it writes, before their extension.</summary>
		public const string Suffix = "_dryrun";

		/// <summary>The extensions of the files the localization pipeline writes, and so the only ones cleaned up.</summary>
		private static readonly string[] Extensions = { ".manifest", ".archive", ".po", ".locres", ".locmeta", ".csv", ".txt", ".locrecord" };

		/// <summary>The file a dry run writes in place of the given one: Dir/Name.ext becomes Dir/Name_dryrun.ext.</summary>
		public static string GetDryRunPath(string FilePath)
		{
			return Path.Combine(Path.GetDirectoryName(FilePath), Path.GetFileNameWithoutExtension(FilePath) + Suffix + Path.GetExtension(FilePath));
		}

		/// <summary>
		/// Whether the given file is one a dry run wrote. A real run must ignore these when it lists the files of a
		/// directory, as a dry run keeps them by default and they are not the project's files.
		/// </summary>
		public static bool IsDryRunFile(string FilePath)
		{
			return Path.GetFileNameWithoutExtension(FilePath).EndsWith(Suffix, StringComparison.OrdinalIgnoreCase);
		}

		/// <summary>
		/// Deletes the files a dry run wrote under the given directory: those whose name ends in the suffix and whose
		/// extension is one the pipeline writes. Nothing else is touched, whatever its name.
		/// Important Note: Only whoever schedules the steps of a dry run should call this, at its start and end: with a scheduler, the cleanup is
		/// the scheduler's responsability alone, and when a single step runs on its own, it is the step's responsability to cleanup itself.
		/// 		/// </summary>
		/// <returns>How many files were deleted.</returns>
		public static int DeleteDryRunFiles(string Directory)
		{
			return DeleteDryRunFiles(Directory, out _);
		}

		/// <summary>
		/// As <see cref="DeleteDryRunFiles(string)"/>, and gives how many could not be deleted. A run that cleans up before
		/// it starts should fail when any could not be, as it would read them in place of the real files.
		/// </summary>
		/// <returns>How many files were deleted.</returns>
		public static int DeleteDryRunFiles(string Directory, out int NumFailed)
		{
			NumFailed = 0;
			if (!System.IO.Directory.Exists(Directory))
			{
				return 0;
			}

			int NumDeleted = 0;
			foreach (string Extension in Extensions)
			{
				foreach (string DryRunFile in System.IO.Directory.GetFiles(Directory, "*" + Suffix + Extension, SearchOption.AllDirectories))
				{
					try
					{
						File.SetAttributes(DryRunFile, FileAttributes.Normal);
						File.Delete(DryRunFile);
						Logger.LogInformation("Deleted dry run file '{DryRunFile}'.", DryRunFile);
						++NumDeleted;
					}
					catch (Exception Ex) when (Ex is IOException || Ex is UnauthorizedAccessException)
					{
						Logger.LogWarning("Could not delete dry run file '{DryRunFile}' ({Message}).", DryRunFile, Ex.Message);
						++NumFailed;
					}
				}
			}
			return NumDeleted;
		}
	}
}
