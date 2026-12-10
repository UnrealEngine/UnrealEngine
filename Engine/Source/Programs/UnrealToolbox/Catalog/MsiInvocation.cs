// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.ComponentModel;
using EpicGames.Core;

namespace UnrealToolbox
{
	internal readonly record struct MsiProcessResult(
		bool ProcessStarted,
		bool TerminalExitObserved,
		bool Cancelled,
		int? ExitCode,
		Exception? Failure);

	internal static class MsiInvocation
	{
		const int ErrorCancelled = 1223;
		const int MsiExitCodeCancelled = 1602;

		internal static ToolCommand CreateInstallCommand(FileReference packageFile)
		{
			return new ToolCommand
			{
				FileName = GetMsiExecPath(),
				Arguments = new List<string> { "/I", packageFile.FullName, "/norestart" }
			};
		}

		internal static ToolCommand CreateUninstallCommand(string productCode)
		{
			if (!MsiProductCode.TryNormalize(productCode, out string normalizedProductCode))
			{
				throw new ArgumentException("The MSI ProductCode is invalid.", nameof(productCode));
			}

			return new ToolCommand
			{
				FileName = GetMsiExecPath(),
				Arguments = new List<string> { "/x", $"{{{normalizedProductCode}}}", "/norestart" }
			};
		}

		internal static string GetMsiExecPath()
		{
			string systemDirectory = Environment.GetFolderPath(Environment.SpecialFolder.System);
			return Path.Combine(systemDirectory, "msiexec.exe");
		}

#pragma warning disable CA1068 // The cancellation token is first to keep the process test seam explicit.
		internal static async Task<MsiProcessResult> RunProcessAsync(
			CancellationToken cancellationToken,
			Func<bool> startProcess,
			Func<Task> waitForExitAsync,
			Action waitForExit,
			Func<int> getExitCode)
		{
			int startBoundary = 0;
			using CancellationTokenRegistration cancellationRegistration = cancellationToken.Register(
				() => Interlocked.CompareExchange(ref startBoundary, -1, 0));
			if (Interlocked.CompareExchange(ref startBoundary, 1, 0) != 0)
			{
				return new MsiProcessResult(false, false, true, null, null);
			}

			bool processStarted;
			try
			{
				processStarted = startProcess();
			}
			catch (Win32Exception exception) when (exception.NativeErrorCode == ErrorCancelled)
			{
				return new MsiProcessResult(false, false, true, null, exception);
			}
			catch (Exception exception)
			{
				return new MsiProcessResult(false, false, false, null, exception);
			}

			if (!processStarted)
			{
				return new MsiProcessResult(false, false, false, null, new InvalidOperationException("The MSI process did not start."));
			}

			bool terminalExitObserved;
			try
			{
				await waitForExitAsync().ConfigureAwait(false);
				terminalExitObserved = true;
			}
			catch (Exception exception)
			{
				try
				{
					waitForExit();
					terminalExitObserved = true;
				}
				catch (Exception synchronousException)
				{
					AggregateException aggregateException = new AggregateException(exception, synchronousException);
					return new MsiProcessResult(true, false, false, null, aggregateException);
				}
			}

			int? exitCode = null;
			Exception? exitCodeFailure = null;
			try
			{
				exitCode = getExitCode();
			}
			catch (Exception exception)
			{
				exitCodeFailure = exception;
			}

			bool cancelled = exitCode == MsiExitCodeCancelled;
			return new MsiProcessResult(true, terminalExitObserved, cancelled, exitCode, exitCodeFailure);
		}
		#pragma warning restore CA1068
	}
}
