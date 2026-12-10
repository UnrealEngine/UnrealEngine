// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using Microsoft.Extensions.Logging;

namespace UnrealBuildBase
{
	/// <summary>
	/// Utility functions for finding and logging reports written by the macOS system crash reporter.
	/// When a process dies from a signal it usually produces no output of its own, so the report in
	/// Library/Logs/DiagnosticReports is often the only record of a callstack on a build machine.
	/// </summary>
	public static class MacCrashReportUtils
	{
		/// <summary>
		/// Finds crash reports written since the given time. Reports are written asynchronously after
		/// the process dies; callers reacting to a signal exit code should wait ~10 seconds before calling.
		/// </summary>
		/// <param name="sinceTimeUtc">Only return reports written at or after this time</param>
		/// <param name="processName">If set, only return reports for the process with this exact name</param>
		/// <param name="searchDirs">Directories to search for reports, or null to search the standard system and $HOME report locations. Tests can pass a scratch directory here.</param>
		/// <returns>Crash report files</returns>
		public static List<FileInfo> FindCrashReports(DateTime sinceTimeUtc, string? processName = null, IEnumerable<string>? searchDirs = null)
		{
			List<string> crashDirs;
			if (searchDirs != null)
			{
				crashDirs = [.. searchDirs];
			}
			else
			{
				crashDirs = ["/Library/Logs/DiagnosticReports"];

				string? homeDir = Environment.GetEnvironmentVariable("HOME");
				if (!String.IsNullOrEmpty(homeDir))
				{
					crashDirs.Add(Path.Combine(homeDir, "Library/Logs/DiagnosticReports"));
				}
			}

			List<FileInfo> reportFiles = [];
			foreach (string crashDir in crashDirs)
			{
				try
				{
					DirectoryInfo crashDirInfo = new(crashDir);
					if (crashDirInfo.Exists)
					{
						// macOS 12+ writes JSON .ips reports named <process>-<date>.ips
						string pattern = (processName == null) ? "*.ips" : $"{processName}-*.ips";
						reportFiles.AddRange(crashDirInfo.EnumerateFiles(pattern, SearchOption.TopDirectoryOnly).Where(x => x.LastWriteTimeUtc >= sinceTimeUtc));
					}
				}
				catch (UnauthorizedAccessException)
				{
					// Not all account types can access /Library/Logs/DiagnosticReports
				}
			}
			return reportFiles;
		}

		/// <summary>
		/// Echoes the contents of crash reports into the log, so the build log captures a callstack for postmortem debugging
		/// </summary>
		/// <param name="reportFiles">The crash reports to log</param>
		/// <param name="logger">Logger to write the reports to</param>
		/// <param name="excludeProcessNames">Skip reports for the processes with these exact names</param>
		public static void LogCrashReports(IEnumerable<FileInfo> reportFiles, ILogger logger, IEnumerable<string>? excludeProcessNames = null)
		{
			foreach (FileInfo reportFile in reportFiles)
			{
				// Report file names are <process>-<date>.ips
				if (excludeProcessNames != null && excludeProcessNames.Any(x => reportFile.Name.StartsWith($"{x}-", StringComparison.OrdinalIgnoreCase)))
				{
					continue;
				}

				logger.LogInformation("Found crash log - {File}", reportFile.FullName);
				try
				{
					foreach (string line in File.ReadAllLines(reportFile.FullName))
					{
						logger.LogInformation("Crash: {Line}", line);
					}
				}
				catch (Exception ex)
				{
					logger.LogWarning(ex, "Failed to read file ({Message})", ex.Message);
				}
			}
		}
	}
}
