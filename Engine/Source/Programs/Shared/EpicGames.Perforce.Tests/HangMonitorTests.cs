// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Threading.Tasks;
using Microsoft.Extensions.Logging;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.Perforce.Tests;

[TestClass]
public class HangMonitorTests
{
	sealed class CaptureLogger : ILogger
	{
		public ConcurrentQueue<(LogLevel Level, string Message)> Entries { get; } = new();

		public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
		public bool IsEnabled(LogLevel logLevel) => true;
		public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
			=> Entries.Enqueue((logLevel, formatter(state, exception)));
	}

	static async Task WaitForEntriesAsync(CaptureLogger logger, int count, int attempts = 100)
	{
		for (int attempt = 0; logger.Entries.Count < count && attempt < attempts; attempt++)
		{
			await Task.Delay(10);
		}
		Assert.IsGreaterThanOrEqualTo(count, logger.Entries.Count);
	}

	[TestMethod]
	public async Task QuietOperationReportsAsInformationAsync()
	{
		CaptureLogger logger = new();
		using HangMonitor monitor = new(TimeSpan.FromMilliseconds(10.0), "test", logger);
		using IDisposable scope = monitor.StartQuietOperation("sync -q //depot/...", TimeSpan.FromMilliseconds(50.0));

		await WaitForEntriesAsync(logger, 2);

		Assert.IsTrue(logger.Entries.TryDequeue(out (LogLevel Level, string Message) started));
		Assert.AreEqual(LogLevel.Information, started.Level);
		StringAssert.Contains(started.Message, "Perforce command started", StringComparison.Ordinal);

		Assert.IsTrue(logger.Entries.TryDequeue(out (LogLevel Level, string Message) ongoing));
		Assert.AreEqual(LogLevel.Information, ongoing.Level);
		StringAssert.Contains(ongoing.Message, "Perforce command still running", StringComparison.Ordinal);
		StringAssert.Contains(ongoing.Message, "no output received", StringComparison.Ordinal);
	}

	[TestMethod]
	public async Task QuietOperationUsesReportIntervalAsync()
	{
		CaptureLogger logger = new();
		using HangMonitor monitor = new(TimeSpan.FromSeconds(5.0), "test", logger);
		using IDisposable scope = monitor.StartQuietOperation("sync -q //depot/...", TimeSpan.FromMilliseconds(20.0));

		await WaitForEntriesAsync(logger, 3);

		foreach ((LogLevel level, _) in logger.Entries)
		{
			Assert.AreEqual(LogLevel.Information, level);
		}
	}

	[TestMethod]
	public async Task NewOperationUpdatesReportScheduleAsync()
	{
		CaptureLogger logger = new();
		using HangMonitor monitor = new(TimeSpan.FromSeconds(1.0), "test", logger);

		IDisposable firstScope = monitor.Start("first");
		await WaitForEntriesAsync(logger, 1, 200);
		firstScope.Dispose();

		using IDisposable secondScope = monitor.StartQuietOperation("second", TimeSpan.FromMilliseconds(20.0));
		await WaitForEntriesAsync(logger, 3, 50);
	}

	[TestMethod]
	public async Task NormalOperationReportsWarningAsync()
	{
		CaptureLogger logger = new();
		using HangMonitor monitor = new(TimeSpan.FromMilliseconds(20.0), "test", logger);
		using IDisposable scope = monitor.Start("info");

		await WaitForEntriesAsync(logger, 1);

		Assert.IsTrue(logger.Entries.TryDequeue(out (LogLevel Level, string Message) warning));
		Assert.AreEqual(LogLevel.Warning, warning.Level);
		StringAssert.Contains(warning.Message, "Hang detected", StringComparison.Ordinal);
	}

	[TestMethod]
	public void InvalidIntervalsAreRejected()
	{
		CaptureLogger logger = new();
		Assert.ThrowsExactly<ArgumentOutOfRangeException>(() => new HangMonitor(TimeSpan.Zero, "test", logger));

		using HangMonitor monitor = new(TimeSpan.FromSeconds(1.0), "test", logger);
		Assert.ThrowsExactly<ArgumentOutOfRangeException>(() => monitor.StartQuietOperation("sync", TimeSpan.Zero));
		Assert.ThrowsExactly<ArgumentOutOfRangeException>(() => monitor.StartQuietOperation("sync", TimeSpan.FromSeconds(-1.0)));
	}

	[TestMethod]
	public void DisposedMonitorRejectsNewOperations()
	{
		CaptureLogger logger = new();
		HangMonitor monitor = new(TimeSpan.FromSeconds(1.0), "test", logger);
		monitor.Dispose();
		monitor.Dispose();

		Assert.ThrowsExactly<ObjectDisposedException>(() => monitor.Start("info"));
		Assert.ThrowsExactly<ObjectDisposedException>(() => monitor.StartQuietOperation("sync", TimeSpan.FromSeconds(1.0)));
	}
}
