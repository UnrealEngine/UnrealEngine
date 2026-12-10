// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using Microsoft.Extensions.Logging;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase;

namespace EpicGames.Build.Tests;

sealed class CapturingLogger : ILogger
{
	public List<(LogLevel Level, string Message)> Entries { get; } = [];
	public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
	public bool IsEnabled(LogLevel logLevel) => true;
	public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
		=> Entries.Add((logLevel, formatter(state, exception)));
}

[TestClass]
public class MacCrashReportUtilsTests
{
	private readonly string _tempDir;

	public MacCrashReportUtilsTests()
	{
		// FindCrashReports() takes the list of directories to search, so the test can use a scratch directory
		// and never reads the real DiagnosticReports folders, which on a Mac could contain genuine recent reports
		_tempDir = Path.Join(Path.GetTempPath(), "epicgames-build-tests-" + Guid.NewGuid().ToString()[..8]);
		Directory.CreateDirectory(_tempDir);
	}

	[TestCleanup]
	public void RemoveTempDir()
	{
		if (Directory.Exists(_tempDir))
		{
			Directory.Delete(_tempDir, true);
		}
	}

	[TestMethod]
	public void FindAndLogCrashReports()
	{
		DateTime sinceTimeUtc = DateTime.UtcNow - TimeSpan.FromHours(1);

		WriteReport("VerseCompilerCmd-2026-07-24-120000.ips", "vni crash", DateTime.UtcNow);
		WriteReport("VerseCompilerCmd-2026-07-20-120000.ips", "stale vni crash", sinceTimeUtc - TimeSpan.FromHours(1));
		WriteReport("VerseCompilerCmd2-2026-07-24-120000.ips", "different tool crash", DateTime.UtcNow);
		WriteReport("snmpd-2026-07-24-120000.ips", "daemon noise", DateTime.UtcNow);
		WriteReport("Dockyard-2026-07-24-120000.ips", "not the dock", DateTime.UtcNow);
		WriteReport("VerseCompilerCmd-2026-07-24-130000.txt", "not a crash report", DateTime.UtcNow);
		WriteReport("UnrealEditor_2026-07-24-120000_MacBuild01.crash", "macOS 11 era report", DateTime.UtcNow);

		// Reports older than the start time, and files that are not .ips reports, are ignored
		List<FileInfo> allReports = MacCrashReportUtils.FindCrashReports(sinceTimeUtc, null, [_tempDir]);
		CollectionAssert.AreEquivalent(
			new[] { "VerseCompilerCmd-2026-07-24-120000.ips", "VerseCompilerCmd2-2026-07-24-120000.ips", "snmpd-2026-07-24-120000.ips", "Dockyard-2026-07-24-120000.ips" },
			allReports.ConvertAll(x => x.Name));

		// Filtering by process name only returns reports for that exact process, not other processes
		// whose names share a prefix
		List<FileInfo> vniReports = MacCrashReportUtils.FindCrashReports(sinceTimeUtc, "VerseCompilerCmd", [_tempDir]);
		Assert.AreEqual(1, vniReports.Count);
		Assert.AreEqual("VerseCompilerCmd-2026-07-24-120000.ips", vniReports[0].Name);

		// Report contents are echoed to the log; excluded process names are skipped (case-insensitively),
		// but not other processes whose names share a prefix
		CapturingLogger logger = new();
		MacCrashReportUtils.LogCrashReports(allReports, logger, ["SNMPD", "mdworker32", "Dock"]);
		Assert.IsTrue(logger.Entries.Any(x => x.Message == "Crash: vni crash"));
		Assert.IsTrue(logger.Entries.Any(x => x.Message == "Crash: different tool crash"));
		Assert.IsTrue(logger.Entries.Any(x => x.Message == "Crash: not the dock"));
		Assert.IsFalse(logger.Entries.Any(x => x.Message.Contains("daemon noise", StringComparison.Ordinal)));
	}

	void WriteReport(string name, string contents, DateTime writeTimeUtc)
	{
		string path = Path.Combine(_tempDir, name);
		File.WriteAllText(path, contents);
		File.SetLastWriteTimeUtc(path, writeTimeUtc);
	}
}
