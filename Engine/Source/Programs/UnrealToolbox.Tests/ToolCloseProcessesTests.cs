// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Diagnostics;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public sealed class ToolCloseProcessesTests
	{
		readonly ITestOutputHelper _output;

		public ToolCloseProcessesTests(ITestOutputHelper output) => _output = output;

		[Fact]
		public Task NativeWindowAcceptsTheDefaultCloseMainWindowRequest()
			=> VerifyNativeWindowCloseAsync("exit", null);

		[Theory]
		[InlineData("hidden", ToolCloseReason.WindowUnavailable)]
		[InlineData("hide", ToolCloseReason.StillRunning)]
		public Task NativeWindowLeavesTheApplicationRunningWhenForceIsDeclined(string behavior, ToolCloseReason expectedReason)
			=> VerifyNativeWindowCloseAsync(behavior, expectedReason);

		async Task VerifyNativeWindowCloseAsync(string behavior, ToolCloseReason? expectedReason)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Native Windows CloseMainWindow contract.");
			string script = Path.Combine(TestDirectories.GetTempPath(), "ToolboxCloseWindow-" + Guid.NewGuid().ToString("N") + ".ps1");
			File.WriteAllText(script, """
				param([string]$closeFixtureBehavior)
				$ErrorActionPreference = 'Stop'
				[Console]::Error.WriteLine('Fixture: PowerShell started')
				Import-Module ($PSHOME + '\Modules\Microsoft.PowerShell.Utility\Microsoft.PowerShell.Utility.psd1')
				[Console]::Error.WriteLine('Fixture: loading Windows Forms')
				Add-Type -AssemblyName System.Windows.Forms
				[Console]::Error.WriteLine('Fixture: compiling native helper')
				Add-Type -TypeDefinition @'
				using System;
				using System.Runtime.InteropServices;
				public static class ToolboxCloseFixtureWindow
				{
					[DllImport("user32.dll", SetLastError = true)]
					public static extern bool SetWindowPos(IntPtr window, IntPtr insertAfter, int x, int y, int width, int height, uint flags);
					[DllImport("user32.dll")]
					public static extern bool IsWindowVisible(IntPtr window);
					[DllImport("user32.dll")]
					public static extern int GetWindowLong(IntPtr window, int index);
					[DllImport("user32.dll")]
					public static extern IntPtr GetDesktopWindow();
					[DllImport("user32.dll")]
					public static extern IntPtr GetWindow(IntPtr window, uint command);
				}
				'@
				[Console]::Error.WriteLine('Fixture: native helper ready')
				$closeFixtureForm = [System.Windows.Forms.Form]::new()
				$closeFixtureForm.Text = 'Toolbox Close fixture'
				$closeFixtureForm.StartPosition = [System.Windows.Forms.FormStartPosition]::Manual
				$closeFixtureForm.Location = [System.Drawing.Point]::new(-32000, -32000)
				$closeFixtureForm.Add_HandleCreated({ [Console]::Error.WriteLine("Fixture: handle created $($closeFixtureForm.Handle)") })
				if ($closeFixtureBehavior -eq 'hide')
				{
					$closeFixtureForm.Add_FormClosing({
						param($sender, $event)
						$event.Cancel = $true
						$closeFixtureForm.Hide()
						[Console]::Error.WriteLine('Fixture: close request hid the window')
					})
				}
				# Set visibility directly because ShowWindow can use the hidden startup state.
				$closeFixtureForm.Add_Shown({
					# SWP_NOSIZE | SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW
					if (-not [ToolboxCloseFixtureWindow]::SetWindowPos($closeFixtureForm.Handle, [IntPtr]::Zero, 0, 0, 0, 0, 0x57))
					{
						throw [System.ComponentModel.Win32Exception]::new([System.Runtime.InteropServices.Marshal]::GetLastWin32Error())
					}
					if ($closeFixtureBehavior -eq 'hidden')
					{
						$closeFixtureForm.Hide()
					}
					[Console]::Error.WriteLine("Fixture: shown handle=$($closeFixtureForm.Handle), visible=$([ToolboxCloseFixtureWindow]::IsWindowVisible($closeFixtureForm.Handle)), owner=$([ToolboxCloseFixtureWindow]::GetWindow($closeFixtureForm.Handle, 4)), style=$([ToolboxCloseFixtureWindow]::GetWindowLong($closeFixtureForm.Handle, -16)), desktopVisible=$([ToolboxCloseFixtureWindow]::IsWindowVisible([ToolboxCloseFixtureWindow]::GetDesktopWindow()))")
					[Console]::WriteLine('ready')
					[Console]::WriteLine([ToolboxCloseFixtureWindow]::IsWindowVisible($closeFixtureForm.Handle))
					[Console]::WriteLine([Environment]::UserInteractive)
					[Console]::WriteLine(([ToolboxCloseFixtureWindow]::GetWindowLong($closeFixtureForm.Handle, -16) -band 0x10000000) -ne 0)
				})
				[Console]::Error.WriteLine('Fixture: starting message loop')
				[System.Windows.Forms.Application]::Run($closeFixtureForm)
				[Console]::Error.WriteLine('Fixture: message loop ended')
				""");
			ProcessStartInfo start = new ProcessStartInfo(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System), "WindowsPowerShell", "v1.0", "powershell.exe"))
			{
				UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true, RedirectStandardError = true,
			};
			foreach (string argument in new[] { "-NoProfile", "-NonInteractive", "-Sta", "-File", script, behavior })
			{
				start.ArgumentList.Add(argument);
			}
			using Process child = Process.Start(start) ?? throw new InvalidOperationException("The native close fixture did not start.");
			Task<string> startupErrors = child.StandardError.ReadToEndAsync();
			try
			{
				using Process caller = Process.GetCurrentProcess();
				_output.WriteLine($"Caller session={caller.SessionId}, child session={child.SessionId}, interactive={Environment.UserInteractive}");
				Stopwatch startup = Stopwatch.StartNew();
				Assert.Equal("ready", await child.StandardOutput.ReadLineAsync().WaitAsync(TimeSpan.FromSeconds(30)));
				Assert.True(Boolean.TryParse(await child.StandardOutput.ReadLineAsync().WaitAsync(TimeSpan.FromSeconds(5)), out bool fixtureVisible), "The fixture did not report native window visibility.");
				Assert.True(Boolean.TryParse(await child.StandardOutput.ReadLineAsync().WaitAsync(TimeSpan.FromSeconds(5)), out bool fixtureInteractive), "The fixture did not report its window station capability.");
				Assert.True(Boolean.TryParse(await child.StandardOutput.ReadLineAsync().WaitAsync(TimeSpan.FromSeconds(5)), out bool fixtureVisibleStyle), "The fixture did not report its native visibility style.");
				Assert.Equal(behavior != "hidden", fixtureVisibleStyle);
				Assert.SkipUnless(behavior == "hidden" || fixtureVisible || fixtureInteractive, "A noninteractive Windows window station did not expose a visible native window. Run this case on an interactive Windows station.");
				child.Refresh();
				while (behavior != "hidden" && !child.HasExited && child.MainWindowHandle == IntPtr.Zero && startup.Elapsed < TimeSpan.FromSeconds(30))
				{
					await Task.Delay(25);
					child.Refresh();
				}
				Assert.False(child.HasExited, child.HasExited ? await startupErrors.WaitAsync(TimeSpan.FromSeconds(5)) : null);
				Assert.True((child.MainWindowHandle != IntPtr.Zero) == (behavior != "hidden"), $"The native fixture did not expose the expected window state within {startup.Elapsed}. See fixture startup output.");
				ToolProcessSnapshot.ProcessInfo identity = new ToolProcessSnapshot.ProcessInfo(child.ProcessName, ProcessUtils.GetProcessImageName(child.Id), child.Id, child.StartTime.ToUniversalTime());
				using ToolCloseProcesses processes = new ToolCloseProcesses(new[] { identity });
				int prompts = 0;
				ToolCloseResult result = await processes.CloseAsync(null, (reason, _) =>
				{
					prompts++;
					Assert.Equal(expectedReason, reason);
					Assert.False(child.HasExited);
					return Task.FromResult(false);
				}, _ => Task.FromResult(true), NullLogger.Instance,
					gracePeriod: expectedReason == null ? null : TimeSpan.FromMilliseconds(250));
				Assert.Equal(expectedReason == null, result.Closed);
				Assert.Equal(expectedReason == null, child.HasExited);
				Assert.Equal(expectedReason == null ? 0 : 1, prompts);
				if (behavior == "hide")
				{
					Stopwatch hiding = Stopwatch.StartNew();
					while (child.MainWindowHandle != IntPtr.Zero && hiding.Elapsed < TimeSpan.FromSeconds(5))
					{
						await Task.Delay(25);
						child.Refresh();
					}
					Assert.Equal(IntPtr.Zero, child.MainWindowHandle);
				}
			}
			finally
			{
				if (!child.HasExited)
				{
					child.Kill();
					child.WaitForExit(5000);
				}
				File.Delete(script);
				_output.WriteLine(await startupErrors.WaitAsync(TimeSpan.FromSeconds(5)));
			}
		}

		[Fact]
		public async Task GracefulClosureAfterTwoSecondsNeedsNoForceApproval()
		{
			using ToolCloseTestProcess child = new ToolCloseTestProcess();
			using ToolCloseProcesses processes = new ToolCloseProcesses(new[] { child.Identity });
			int prompts = 0;
			ToolCloseResult result = await processes.CloseAsync(async token =>
			{
				await Task.Delay(TimeSpan.FromSeconds(3), token);
				child.Process.StandardInput.Close();
				await child.Process.WaitForExitAsync(token);
			}, (_, _) => { prompts++; return Task.FromResult(false); }, _ => Task.FromResult(true), NullLogger.Instance);
			Assert.True(result.Closed);
			Assert.True(child.Process.HasExited);
			Assert.Equal(0, prompts);
		}

		[Fact]
		public async Task DecliningForceLeavesBothTheApplicationAndAnUnrelatedProcessRunning()
		{
			using ToolCloseTestProcess child = new ToolCloseTestProcess();
			using ToolCloseTestProcess unrelated = new ToolCloseTestProcess();
			using ToolCloseProcesses processes = new ToolCloseProcesses(new[] { child.Identity });
			int prompts = 0;
			ToolCloseResult result = await processes.CloseAsync(null, (_, _) =>
			{
				prompts++;
				Assert.False(child.Process.HasExited);
				return Task.FromResult(false);
			}, _ => Task.FromResult(true), NullLogger.Instance);
			processes.Dispose();
			Assert.False(result.Closed);
			Assert.Null(result.Error);
			Assert.Equal(1, prompts);
			Assert.False(child.Process.HasExited);
			Assert.False(unrelated.Process.HasExited);
		}

		[Fact]
		public async Task ApprovedForceClosesOnlyTheCapturedApplication()
		{
			using ToolCloseTestProcess child = new ToolCloseTestProcess();
			using ToolCloseTestProcess unrelated = new ToolCloseTestProcess();
			using ToolCloseProcesses processes = new ToolCloseProcesses(new[] { child.Identity });
			ToolCloseResult result = await processes.CloseAsync(null, (_, _) => Task.FromResult(true), _ => Task.FromResult(true), NullLogger.Instance);
			Assert.True(result.Closed);
			Assert.True(child.Process.HasExited);
			Assert.False(unrelated.Process.HasExited);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task ForceClosesTheApplicationAndItsChildOnlyAfterApproval(bool approve)
		{
			using ToolCloseTestProcess unrelated = new ToolCloseTestProcess();
			ProcessStartInfo start = new ProcessStartInfo(OperatingSystem.IsWindows()
				? Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System), "WindowsPowerShell", "v1.0", "powershell.exe") : "/bin/sh")
			{
				UseShellExecute = false, CreateNoWindow = true, RedirectStandardInput = true, RedirectStandardOutput = true,
			};
			if (OperatingSystem.IsWindows())
			{
				foreach (string argument in new[] { "-NoProfile", "-NonInteractive", "-Command", """
					$closeChildStart = New-Object System.Diagnostics.ProcessStartInfo
					$closeChildStart.FileName = (Get-Process -Id $PID).Path
					$closeChildStart.Arguments = '-NoProfile -NonInteractive -Command "Start-Sleep -Seconds 600"'
					$closeChildStart.UseShellExecute = $false
					$closeChildStart.CreateNoWindow = $true
					$closeChild = [System.Diagnostics.Process]::Start($closeChildStart)
					[Console]::WriteLine($closeChild.Id)
					[Console]::ReadLine() | Out-Null
					""" })
				{
					start.ArgumentList.Add(argument);
				}
			}
			else
			{
				start.ArgumentList.Add("-c");
				start.ArgumentList.Add("sleep 600 & echo $!; read toolbox_force_close_parent");
			}
			using Process parent = Process.Start(start) ?? throw new InvalidOperationException("The disposable process tree did not start.");
			Process? child = null;
			try
			{
				using CancellationTokenSource readiness = new CancellationTokenSource(TimeSpan.FromSeconds(10));
				int childId = Int32.Parse(await parent.StandardOutput.ReadLineAsync(readiness.Token)
					?? throw new InvalidOperationException("The disposable process tree exited before readiness."));
				child = Process.GetProcessById(childId);
				ToolProcessSnapshot.ProcessInfo identity = new ToolProcessSnapshot.ProcessInfo(parent.ProcessName,
					OperatingSystem.IsWindows() ? ProcessUtils.GetProcessImageName(parent.Id) : parent.MainModule?.FileName,
					parent.Id, parent.StartTime.ToUniversalTime());
				using ToolCloseProcesses processes = new ToolCloseProcesses(new[] { identity });
				int prompts = 0;
				ToolCloseResult result = await processes.CloseAsync(null, (_, _) =>
				{
					prompts++;
					Assert.False(parent.HasExited);
					Assert.False(child.HasExited);
					return Task.FromResult(approve);
				}, _ => Task.FromResult(true), NullLogger.Instance);
				Assert.Equal(1, prompts);
				Assert.Equal(approve, result.Closed);
				if (approve)
				{
					using CancellationTokenSource exited = new CancellationTokenSource(TimeSpan.FromSeconds(5));
					await child.WaitForExitAsync(exited.Token);
				}
				Assert.Equal(approve, parent.HasExited);
				Assert.Equal(approve, child.HasExited);
				Assert.False(unrelated.Process.HasExited);
			}
			finally
			{
				if (child != null && !child.HasExited)
				{
					child.Kill(entireProcessTree: true);
					child.WaitForExit(5000);
				}
				child?.Dispose();
				if (!parent.HasExited)
				{
					parent.Kill(entireProcessTree: true);
					parent.WaitForExit(5000);
				}
			}
		}

		[Fact]
		public async Task SuccessfulHelperReplyCannotReplaceApplicationExit()
		{
			using ToolCloseTestProcess child = new ToolCloseTestProcess();
			using ToolCloseProcesses processes = new ToolCloseProcesses(new[] { child.Identity });
			int prompts = 0;
			ToolCloseResult result = await processes.CloseAsync(_ => Task.CompletedTask,
				(_, _) => { prompts++; return Task.FromResult(false); }, _ => Task.FromResult(true), NullLogger.Instance,
				gracePeriod: TimeSpan.FromMilliseconds(25));
			Assert.False(result.Closed);
			Assert.Equal(1, prompts);
			Assert.False(child.Process.HasExited);
		}

		[Fact]
		public async Task FailedHelperStillAsksBeforeForcingTheApplication()
		{
			using ToolCloseTestProcess child = new ToolCloseTestProcess();
			using ToolCloseProcesses processes = new ToolCloseProcesses(new[] { child.Identity });
			int prompts = 0;
			ToolCloseResult result = await processes.CloseAsync(_ => Task.FromException(new InvalidOperationException("Helper refused closure.")),
				(_, _) => { prompts++; return Task.FromResult(false); }, _ => Task.FromResult(true), NullLogger.Instance);
			Assert.False(result.Closed);
			Assert.Equal(1, prompts);
			Assert.False(child.Process.HasExited);
		}

		[Fact]
		public async Task ChangedApplicationContextRefusesForceAfterApproval()
		{
			using ToolCloseTestProcess child = new ToolCloseTestProcess();
			using ToolCloseProcesses processes = new ToolCloseProcesses(new[] { child.Identity });
			ToolCloseResult result = await processes.CloseAsync(null, (_, _) => Task.FromResult(true), _ => Task.FromResult(false), NullLogger.Instance);
			Assert.False(result.Closed);
			Assert.NotNull(result.Error);
			Assert.False(child.Process.HasExited);
		}

		[Fact]
		public async Task ForcePromptWaitsForCancelledCloseHelperCleanup()
		{
			using ToolCloseTestProcess child = new ToolCloseTestProcess();
			using ToolCloseProcesses processes = new ToolCloseProcesses(new[] { child.Identity });
			bool cleanupFinished = false;
			ToolCloseResult result = await processes.CloseAsync(async token =>
			{
				try
				{
					await Task.Delay(Timeout.Infinite, token);
				}
				finally
				{
					await Task.Delay(25);
					cleanupFinished = true;
				}
			}, (_, _) =>
			{
				Assert.True(cleanupFinished);
				return Task.FromResult(false);
			}, _ => Task.FromResult(true), NullLogger.Instance, gracePeriod: TimeSpan.FromMilliseconds(25));
			Assert.False(result.Closed);
			Assert.False(child.Process.HasExited);
		}

		[Fact]
		public async Task CancellationWhileForceApprovalIsPendingLeavesTheApplicationRunning()
		{
			using ToolCloseTestProcess child = new ToolCloseTestProcess();
			using ToolCloseProcesses processes = new ToolCloseProcesses(new[] { child.Identity });
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			TaskCompletionSource prompted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource<bool> approval = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
			Task<ToolCloseResult> operation = processes.CloseAsync(null, (_, _) =>
			{
				prompted.SetResult();
				return approval.Task;
			}, _ => Task.FromResult(true), NullLogger.Instance, cancellationToken: cancellation.Token);
			await prompted.Task.WaitAsync(TimeSpan.FromSeconds(5));
			cancellation.Cancel();
			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => operation);
			approval.SetResult(true);
			Assert.False(child.Process.HasExited);
		}

		[Fact]
		public void ReusedProcessIdDoesNotAdmitAnotherProcess()
		{
			using ToolCloseTestProcess child = new ToolCloseTestProcess();
			ToolProcessSnapshot.ProcessInfo stale = child.Identity with { StartedUtc = child.Identity.StartedUtc!.Value.AddSeconds(-1) };
			Assert.Throws<InvalidOperationException>(() => new ToolCloseProcesses(new[] { stale }));
			Assert.False(child.Process.HasExited);
		}

		[Fact]
		public async Task CancellationDuringTheGracefulRequestNeverForcesTheApplication()
		{
			using ToolCloseTestProcess child = new ToolCloseTestProcess();
			using ToolCloseProcesses processes = new ToolCloseProcesses(new[] { child.Identity });
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			TaskCompletionSource requested = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int prompts = 0;
			Task<ToolCloseResult> operation = processes.CloseAsync(async token =>
			{
				requested.SetResult();
				await Task.Delay(Timeout.Infinite, token);
			}, (_, _) => { prompts++; return Task.FromResult(true); }, _ => Task.FromResult(true), NullLogger.Instance,
				gracePeriod: TimeSpan.FromMinutes(1), cancellationToken: cancellation.Token);
			await requested.Task.WaitAsync(TimeSpan.FromSeconds(5));
			cancellation.Cancel();
			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => operation);
			Assert.Equal(0, prompts);
			Assert.False(child.Process.HasExited);
		}
	}

	internal sealed class ToolCloseTestProcess : IDisposable
	{
		internal Process Process { get; }
		internal ToolProcessSnapshot.ProcessInfo Identity { get; }

		internal ToolCloseTestProcess(string? executablePath = null)
		{
			ProcessStartInfo start = new ProcessStartInfo(executablePath ?? (OperatingSystem.IsWindows() ? Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System), "findstr.exe") : "/bin/cat"))
			{
				CreateNoWindow = true,
				UseShellExecute = false,
				RedirectStandardInput = true,
				RedirectStandardOutput = true,
				RedirectStandardError = true,
			};
			if (OperatingSystem.IsWindows())
			{
				start.ArgumentList.Add(".*");
			}
			Process = Process.Start(start) ?? throw new InvalidOperationException("The disposable close fixture did not start.");
			try
			{
				if (!OperatingSystem.IsWindows())
				{
					// Unix can expose the parent's executable until the child completes exec.
					const string Ready = "toolbox-close-ready";
					Process.StandardInput.WriteLine(Ready);
					Process.StandardInput.Flush();
					using CancellationTokenSource readiness = new CancellationTokenSource(TimeSpan.FromSeconds(5));
					while (!(Process.StandardOutput.ReadLineAsync(readiness.Token).AsTask().GetAwaiter().GetResult()
						?? throw new InvalidOperationException("The disposable close fixture exited before readiness.")).EndsWith(Ready, StringComparison.Ordinal))
					{
					}
				}
				string? executable = OperatingSystem.IsWindows() ? ProcessUtils.GetProcessImageName(Process.Id) : Process.MainModule?.FileName;
				Identity = new ToolProcessSnapshot.ProcessInfo(Process.ProcessName, executable, Process.Id, Process.StartTime.ToUniversalTime());
			}
			catch
			{
				Dispose();
				throw;
			}
		}

		public void Dispose()
		{
			if (!Process.HasExited)
			{
				Process.Kill();
				Process.WaitForExit(5000);
			}
			Process.Dispose();
		}
	}
}
