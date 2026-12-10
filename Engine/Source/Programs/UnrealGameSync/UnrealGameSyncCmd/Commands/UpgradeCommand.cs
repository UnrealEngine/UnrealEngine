// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Net.Http;
using System.Reflection;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Extensions.Logging;

using EpicGames.Core;

using UnrealGameSync;
using UnrealGameSyncCmd.Utils;

namespace UnrealGameSyncCmd.Commands
{
	internal class UpgradeCommandOptions
	{
		[CommandLine("-Check")]
		public bool Check { get; set; }

		[CommandLine("-Force")]
		public bool Force { get; set; }
	}

	internal class UpgradeCommand : ICommand
	{
		private const string IncomingSuffix = ".ugsincoming";
		private const string ReplacedSuffix = ".ugsold";

		public static async Task ExecuteAsync(ILogger logger, CommandLineArguments args)
		{
			UpgradeCommandOptions options = new UpgradeCommandOptions();
			args.ApplyTo(options);
			string? targetDirStr = args.GetStringOrDefault("-TargetDir=", null);
			args.CheckAllArgumentsUsed(logger);

			DirectoryReference currentDir = new FileReference(Assembly.GetExecutingAssembly().Location).Directory;
			DirectoryReference targetDir = (targetDirStr == null) ? currentDir : DirectoryReference.Combine(currentDir, targetDirStr);

			// Ahead of the version checks below: an interrupted run can leave the installation already reporting
			// the new version, and repair must not depend on an upgrade being available or on reaching the server
			RecoverInterruptedUpgrade(targetDir, logger);

			string currentVersion = VersionUtils.GetVersion();

			string? latestVersion = await VersionUtils.GetLatestVersionAsync(logger, CancellationToken.None);
			if (latestVersion == null)
			{
				return;
			}
			if (latestVersion.Equals(currentVersion, StringComparison.OrdinalIgnoreCase) && !options.Force)
			{
				logger.LogInformation("You are running the latest version ({Version})", currentVersion);
				return;
			}
			if (options.Check)
			{
				logger.LogWarning("A newer version of UGS is available ({NewVersion})", latestVersion);
				return;
			}

			using (HttpClient httpClient = new HttpClient())
			{
				Uri baseUrl = new Uri(DeploymentSettings.Instance.HordeUrl ?? String.Empty);

				DirectoryReference.CreateDirectory(targetDir);

				FileReference tempFile = FileReference.Combine(targetDir, "update.zip");
				using (Stream requestStream = await httpClient.GetStreamAsync(new Uri(baseUrl, $"api/v1/tools/{VersionUtils.GetUpgradeToolName()}?action=download")))
				{
					using (Stream tempFileStream = FileReference.Open(tempFile, FileMode.Create, FileAccess.Write, FileShare.None))
					{
						await requestStream.CopyToAsync(tempFileStream);
					}
				}

				using (FileStream stream = FileReference.Open(tempFile, FileMode.Open, FileAccess.Read, FileShare.Read))
				{
					using (ZipArchive archive = new ZipArchive(stream, ZipArchiveMode.Read, true))
					{
						foreach (ZipArchiveEntry entry in archive.Entries)
						{
							// Directory entries have an empty name; the tree is created as files are extracted
							if (entry.Name.Length == 0)
							{
								continue;
							}

							FileReference targetFile = FileReference.Combine(targetDir, entry.FullName);
							if (!targetFile.IsUnderDirectory(targetDir))
							{
								throw new InvalidDataException("Attempt to extract file outside source directory");
							}

							// These are reserved for staging; recovery would later delete or move a payload file
							// that happened to use one
							if (entry.Name.EndsWith(IncomingSuffix, StringComparison.Ordinal) || entry.Name.EndsWith(ReplacedSuffix, StringComparison.Ordinal))
							{
								throw new InvalidDataException($"Archive entry uses a reserved suffix: {entry.FullName}");
							}

							ReplaceFile(entry, targetFile);
						}
					}
				}

				// Kept on failure for inspection; not staging-suffixed, so recovery never cleans it up
				TryDelete(tempFile);
			}
		}

		/// <summary>
		/// Extracts a single entry to its target, replacing rather than truncating whatever is already there.
		/// The upgrade normally targets the directory this process is running from, and the CLI is a
		/// self-contained deployment, so truncating a target the runtime has mapped kills the upgrade partway
		/// through and leaves the installation unable to upgrade itself again.
		/// The aside-and-restore fallback is not atomic, so it narrows rather than closes the window in which a
		/// kill leaves a target absent; <see cref="RecoverInterruptedUpgrade"/> repairs that on the next run.
		/// </summary>
		private static void ReplaceFile(ZipArchiveEntry entry, FileReference targetFile)
		{
			DirectoryReference.CreateDirectory(targetFile.Directory);

			FileReference incomingFile = new FileReference(targetFile.FullName + IncomingSuffix);
			entry.ExtractToFile_CrossPlatform(incomingFile.FullName, true);

			// Atomic on platforms that allow replacing a mapped file, which keeps the target present throughout
			try
			{
				FileReference.Move(incomingFile, targetFile, true);
				return;
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
			{
				// Windows will not replace a file that is mapped; fall through to moving the target aside
			}

			if (!FileReference.Exists(targetFile))
			{
				FileReference.Move(incomingFile, targetFile);
				return;
			}

			// The aside path is cleared before the target is disturbed, so failing to clear it cannot leave the
			// target missing. Once the target has moved, the only failure left is restored below.
			FileReference replacedFile = new FileReference(targetFile.FullName + ReplacedSuffix);
			TryDelete(replacedFile);
			if (FileReference.Exists(replacedFile))
			{
				throw new IOException($"Unable to remove {replacedFile} to make room for replacing {targetFile}");
			}

			FileReference.Move(targetFile, replacedFile);
			try
			{
				FileReference.Move(incomingFile, targetFile);
			}
			catch
			{
				// A failed restore must not mask why the replacement failed; the aside copy is then left for
				// RecoverInterruptedUpgrade to put back
				try
				{
					FileReference.Move(replacedFile, targetFile);
				}
				catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
				{
				}
				throw;
			}

			TryDelete(replacedFile);
		}

		/// <summary>
		/// Puts back anything a previous run left aside after being interrupted between the two renames in
		/// <see cref="ReplaceFile"/>, and clears stale staging files. A file is only restored when its target
		/// is absent, so this cannot undo an upgrade that completed.
		/// </summary>
		private static void RecoverInterruptedUpgrade(DirectoryReference targetDir, ILogger logger)
		{
			if (!DirectoryReference.Exists(targetDir))
			{
				return;
			}

			// Materialized because the loop renames files within the tree being enumerated
			List<FileReference> replacedFiles = new List<FileReference>(DirectoryReference.EnumerateFiles(targetDir, "*" + ReplacedSuffix, SearchOption.AllDirectories));
			foreach (FileReference replacedFile in replacedFiles)
			{
				// Windows 8.3 short names can match a wildcard the long name does not. Ordinal because only the
				// lowercase suffix below is ever written.
				if (!replacedFile.FullName.EndsWith(ReplacedSuffix, StringComparison.Ordinal))
				{
					continue;
				}

				FileReference targetFile = new FileReference(replacedFile.FullName[..^ReplacedSuffix.Length]);
				if (FileReference.Exists(targetFile))
				{
					TryDelete(replacedFile);
				}
				else
				{
					logger.LogWarning("Restoring {TargetFile}, left aside by an interrupted upgrade", targetFile);
					FileReference.Move(replacedFile, targetFile);
				}
			}

			List<FileReference> incomingFiles = new List<FileReference>(DirectoryReference.EnumerateFiles(targetDir, "*" + IncomingSuffix, SearchOption.AllDirectories));
			foreach (FileReference incomingFile in incomingFiles)
			{
				if (incomingFile.FullName.EndsWith(IncomingSuffix, StringComparison.Ordinal))
				{
					TryDelete(incomingFile);
				}
			}
		}

		/// <summary>
		/// Deletes a file if the platform allows it. Windows refuses to unlink a mapped image, and callers
		/// treat that as non-fatal.
		/// </summary>
		private static void TryDelete(FileReference file)
		{
			try
			{
				FileReference.Delete(file);
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
			{
			}
		}
	}
}
