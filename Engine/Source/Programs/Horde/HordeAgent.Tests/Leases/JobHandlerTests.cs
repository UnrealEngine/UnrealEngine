// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Diagnostics;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using HordeAgent.Leases.Handlers;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace HordeAgent.Tests.Leases;

[TestClass]
public class JobHandlerTests
{
	[TestMethod]
	public async Task WaitForDriverExitCancelledWhileReadingOutputKillsDriverAsync()
	{
		using ManagedProcessGroup processGroup = new();
		using ManagedProcess process = StartDriverStandIn(processGroup);
		using ExitCheck exitCheck = new(process);
		Assert.IsFalse(exitCheck.HasExited);

		using CancellationTokenSource cancellationSource = new(TimeSpan.FromSeconds(1.0));
		Task<int> wait = JobHandler.WaitForDriverProcessExitAsync(process, NullLogger.Instance, cancellationSource.Token);
		Assert.AreSame(wait, await Task.WhenAny(wait, Task.Delay(TimeSpan.FromSeconds(30.0))), "Cancelling did not end the wait");
		await Assert.ThrowsAsync<OperationCanceledException>(() => wait);

		Assert.IsTrue(exitCheck.HasExited);
	}

	[TestMethod]
	public async Task WaitForDriverExitFailedWhileReadingOutputKillsDriverAsync()
	{
		using ManagedProcessGroup processGroup = new();
		using ManagedProcess process = StartDriverStandIn(processGroup);
		using ExitCheck exitCheck = new(process);
		Assert.IsFalse(exitCheck.HasExited);

		InvalidOperationException ex = await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => JobHandler.WaitForDriverProcessExitAsync(process, new FailFirstLogger(), CancellationToken.None));
		Assert.AreEqual(FailFirstLogger.Message, ex.Message);

		Assert.IsTrue(exitCheck.HasExited);
	}

	[TestMethod]
	public async Task WaitForDriverExitKillsDriverEvenIfLoggingTheKillFailsAsync()
	{
		using ManagedProcessGroup processGroup = new();
		using ManagedProcess process = StartDriverStandIn(processGroup);
		using ExitCheck exitCheck = new(process);
		Assert.IsFalse(exitCheck.HasExited);

		using CancellationTokenSource cancellationSource = new(TimeSpan.FromSeconds(1.0));
		await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => JobHandler.WaitForDriverProcessExitAsync(process, new FailKillLogger(), cancellationSource.Token));

		Assert.IsTrue(SpinWait.SpinUntil(() => exitCheck.HasExited, TimeSpan.FromSeconds(10.0)), "The driver was not killed");
	}

	// Keeps writing output and never exits on its own, like a driver that is still finalizing when its grace period expires
	static ManagedProcess StartDriverStandIn(ManagedProcessGroup processGroup)
	{
		if (OperatingSystem.IsWindows())
		{
			return new ManagedProcess(processGroup, Path.Combine(Environment.SystemDirectory, "ping.exe"), "-n 3600 127.0.0.1", null, null, ProcessPriorityClass.Normal);
		}
		return new ManagedProcess(processGroup, "/bin/sh", "-c \"while :; do echo tick; sleep 1; done\"", null, null, ProcessPriorityClass.Normal);
	}

	// ManagedProcess.HasExited is true for a running process on Windows, so check through a separate handle there
	sealed class ExitCheck(ManagedProcess process) : IDisposable
	{
		readonly Process? _frameworkProcess = OperatingSystem.IsWindows() ? Process.GetProcessById(process.Id) : null;

		public bool HasExited => _frameworkProcess?.HasExited ?? process.HasExited;

		public void Dispose() => _frameworkProcess?.Dispose();
	}

	// Fails only when logging that the driver is being killed
	sealed class FailKillLogger : ILogger
	{
		public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
		public bool IsEnabled(LogLevel logLevel) => true;
		public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
		{
			if (formatter(state, exception).StartsWith("Killing job driver", StringComparison.Ordinal))
			{
				throw new InvalidOperationException("Logging failed");
			}
		}
	}

	// Fails on the first line of output only, so the original exception is the one that comes back
	sealed class FailFirstLogger : ILogger
	{
		public const string Message = "Logging failed";

		int _numCalls;

		public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
		public bool IsEnabled(LogLevel logLevel) => true;
		public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
		{
			if (Interlocked.Increment(ref _numCalls) == 1)
			{
				throw new InvalidOperationException(Message);
			}
		}
	}
}
