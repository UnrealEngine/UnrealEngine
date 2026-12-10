// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Win32.SafeHandles;
using Xunit;

namespace UnrealToolbox.Tests
{
	public sealed class ToolUpdateProcessWaitTests
	{
		[DllImport("kernel32.dll", SetLastError = true)]
		[return: MarshalAs(UnmanagedType.Bool)]
		static extern bool GetExitCodeProcess(SafeWaitHandle process, out uint exitCode);

		static Process StartChild()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "The tool update handoff is Windows-only.");
			ProcessStartInfo startInfo = new ProcessStartInfo(Path.Combine(Environment.SystemDirectory, "WindowsPowerShell", "v1.0", "powershell.exe"))
			{
				UseShellExecute = false,
				CreateNoWindow = true,
				RedirectStandardInput = true,
			};
			startInfo.ArgumentList.Add("-NoProfile");
			startInfo.ArgumentList.Add("-NonInteractive");
			startInfo.ArgumentList.Add("-Command");
			startInfo.ArgumentList.Add("[Console]::ReadLine() | Out-Null");
			return Process.Start(startInfo) ?? throw new InvalidOperationException("Could not start the isolated test child.");
		}

		static async Task StopChildAsync(Process child)
		{
			child.StandardInput.Close();
			try
			{
				await child.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(10));
			}
			catch (TimeoutException)
			{
				// Only clean up the process this test created, never an installed application.
				child.Kill(entireProcessTree: true);
				await child.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(10));
				throw;
			}
		}

		[Fact]
		public async Task WaitRequiresEveryCapturedProcessToExitAndAllowsDuplicatePids()
		{
			using Process first = StartChild();
			using Process second = StartChild();
			try
			{
				using ToolUpdateProcessWait processWait = new ToolUpdateProcessWait(new[] { first.Id, second.Id, first.Id });
				using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(20));
				Task completion = processWait.WaitAsync(timeout.Token);
				Assert.False(completion.IsCompleted);
				await StopChildAsync(first);
				Assert.False(completion.IsCompleted);
				await StopChildAsync(second);
				await completion;
			}
			finally
			{
				await StopChildAsync(first);
				await StopChildAsync(second);
			}
		}

		[Fact]
		public async Task CancellingTheWaitDoesNotTerminateTheApplication()
		{
			using Process child = StartChild();
			try
			{
				using ToolUpdateProcessWait processWait = new ToolUpdateProcessWait(new[] { child.Id });
				using CancellationTokenSource cancellation = new CancellationTokenSource();
				Task completion = processWait.WaitAsync(cancellation.Token);
				Assert.False(completion.IsCompleted);
				cancellation.Cancel();
				await Assert.ThrowsAnyAsync<OperationCanceledException>(() => completion.WaitAsync(TimeSpan.FromSeconds(5)));
				Assert.False(child.HasExited);
			}
			finally
			{
				await StopChildAsync(child);
			}
		}

		[Fact]
		public async Task AlreadyExitedProcessDoesNotPreventAnUpdate()
		{
			using Process child = StartChild();
			await StopChildAsync(child);
			using ToolUpdateProcessWait processWait = new ToolUpdateProcessWait(new[] { child.Id });
			await processWait.WaitAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5));
		}

		[Fact]
		public async Task ProcessRemovedBeforeCaptureDoesNotPreventAnUpdate()
		{
			int processId;
			using (Process child = StartChild())
			{
				processId = child.Id;
				await StopChildAsync(child);
			}
			using ToolUpdateProcessWait processWait = new ToolUpdateProcessWait(new[] { processId });
			await processWait.WaitAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5));
		}

		[Fact]
		public async Task CancellationAfterProcessExitDoesNotFaultCleanup()
		{
			using Process child = StartChild();
			try
			{
				using ToolUpdateProcessWait processWait = new ToolUpdateProcessWait(new[] { child.Id });
				using CancellationTokenSource cancellation = new CancellationTokenSource();
				Task completion = processWait.WaitAsync(cancellation.Token);
				await StopChildAsync(child);
				await completion.WaitAsync(TimeSpan.FromSeconds(5));
				cancellation.Cancel();
				Assert.True(completion.IsCompletedSuccessfully);
			}
			finally
			{
				await StopChildAsync(child);
			}
		}

		[Fact]
		public async Task ProcessDisappearingDuringCaptureDoesNotBypassRemainingProcesses()
		{
			using Process child = StartChild();
			try
			{
				int captures = 0;
				SafeWaitHandle Capture(int processId)
				{
					captures++;
					if (processId == Int32.MaxValue)
					{
						// Deterministically model OpenProcess observing a process that has just disappeared.
						throw new Win32Exception(87);
					}
					return ToolUpdateProcessWait.OpenProcessForWait(processId);
				}
				using ToolUpdateProcessWait processWait = new ToolUpdateProcessWait(new[] { Int32.MaxValue, child.Id, child.Id }, Capture);
				Assert.Equal(2, captures);
				using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(10));
				Task completion = processWait.WaitAsync(timeout.Token);
				Assert.False(completion.IsCompleted);
				await StopChildAsync(child);
				await completion;
			}
			finally
			{
				await StopChildAsync(child);
			}
		}

		[Theory]
		[InlineData(5)]
		[InlineData(6)]
		public async Task CaptureFailureRejectsTheRequestAndDisposesPreviouslyCapturedHandles(int errorCode)
		{
			using Process child = StartChild();
			try
			{
				using SafeWaitHandle handle = ToolUpdateProcessWait.OpenProcessForWait(child.Id);
				SafeWaitHandle Capture(int processId)
					=> processId == child.Id ? handle : throw new Win32Exception(errorCode);
				Win32Exception exception = Assert.Throws<Win32Exception>(() =>
					new ToolUpdateProcessWait(new[] { child.Id, Int32.MaxValue }, Capture));
				Assert.Equal(errorCode, exception.NativeErrorCode);
				Assert.True(handle.IsClosed);
				Assert.False(child.HasExited);
			}
			finally
			{
				await StopChildAsync(child);
			}
		}

		[Fact]
		public async Task CapturedHandleCanWaitButCannotQueryTheProcess()
		{
			using Process child = StartChild();
			try
			{
				using SafeWaitHandle handle = ToolUpdateProcessWait.OpenProcessForWait(child.Id);
				// Querying the exit code requires additional access that the update guard must not request.
				bool queried = GetExitCodeProcess(handle, out _);
				int errorCode = Marshal.GetLastPInvokeError();
				Assert.False(queried);
				Assert.Equal(5, errorCode);
				using ToolUpdateProcessWait processWait = new ToolUpdateProcessWait(new[] { child.Id }, _ => handle);
				using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(10));
				Task completion = processWait.WaitAsync(timeout.Token);
				Assert.False(completion.IsCompleted);
				await StopChildAsync(child);
				await completion;
				processWait.Dispose();
				Assert.True(handle.IsClosed);
			}
			finally
			{
				await StopChildAsync(child);
			}
		}

		[Theory]
		[InlineData(0)]
		[InlineData(-1)]
		public void InvalidProcessIdsAreRejectedBeforeOpeningHandles(int processId)
		{
			Assert.Throws<ArgumentException>(() => new ToolUpdateProcessWait(new[] { processId }));
		}

		[Fact]
		public void ProcessWaitRejectsSelfAndUnboundedLists()
		{
			Assert.Throws<ArgumentException>(() => new ToolUpdateProcessWait(new[] { Environment.ProcessId }));
			Assert.Throws<ArgumentException>(() => new ToolUpdateProcessWait(Array.Empty<int>()));
			Assert.Throws<ArgumentException>(() => new ToolUpdateProcessWait(Enumerable.Repeat(1, 65).ToArray()));
		}
	}
}
