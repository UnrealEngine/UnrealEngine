// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.IO.Pipes;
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

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public void CloseAcceptsCanonicalCaseAliasesOfTheCapturedImage(bool upperCase)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows image paths can differ in casing.");
			using ToolCloseTestProcess child = new ToolCloseTestProcess();
			string image = Assert.IsType<string>(child.Identity.ExecutablePath);
			using ToolCloseProcesses processes = new ToolCloseProcesses(new[] { child.Identity with { ExecutablePath = upperCase ? image.ToUpperInvariant() : image.ToLowerInvariant() } });
			Assert.False(child.Process.HasExited);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task TerminalCloseResponseSurvivesADelayedRead(bool accepted)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal helper close endpoint.");
			using ToolCloseTestProcess child = new ToolCloseTestProcess();
			using CancellationTokenSource listener = new CancellationTokenSource();
			TaskCompletionSource delivered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			Task server = TerminalCloseProtocol.ListenAsync(child.Process, _ => { delivered.TrySetResult(); return Task.FromResult(accepted); }, listener.Token);
			try
			{
				using NamedPipeClientStream pipe = new NamedPipeClientStream(".", TerminalCloseProtocol.PipeName(child.Process), PipeDirection.InOut,
					PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly);
				await pipe.ConnectAsync(5000, TestContext.Current.CancellationToken);
				await pipe.WriteAsync(new byte[] { 1 }, TestContext.Current.CancellationToken);
				await delivered.Task.WaitAsync(TimeSpan.FromSeconds(5));
				await Task.Delay(100, TestContext.Current.CancellationToken);
				byte[] response = new byte[1];
				Assert.Equal(1, await pipe.ReadAsync(response, TestContext.Current.CancellationToken));
				Assert.Equal(accepted ? (byte)1 : (byte)0, response[0]);
			}
			finally
			{
				listener.Cancel();
				try { await server; }
				catch (OperationCanceledException) when (listener.IsCancellationRequested) { }
			}
		}

		[Fact]
		public async Task TerminalCloseRequestForAnUnavailableProcessDoesNotAbortFallback()
		{
			using Process unavailable = new Process();
			Assert.False(await TerminalCloseProtocol.TryRequestAsync(unavailable, true, TestContext.Current.CancellationToken));
		}

		[Fact]
		public async Task TerminalCloseListenerRetriesAfterAShortcutFailure()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal helper close endpoint.");
			using ToolCloseTestProcess child = new ToolCloseTestProcess();
			using CancellationTokenSource listener = new CancellationTokenSource();
			int requests = 0;
			Task server = TerminalCloseProtocol.ListenAsync(child.Process, _ =>
			{
				if (++requests == 1)
				{
					throw new Win32Exception(5);
				}
				child.Process.StandardInput.Close();
				return Task.FromResult(true);
			}, listener.Token);
			try
			{
				using (NamedPipeClientStream disconnected = new NamedPipeClientStream(".", TerminalCloseProtocol.PipeName(child.Process), PipeDirection.InOut,
					PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly))
				{
					await disconnected.ConnectAsync(5000, TestContext.Current.CancellationToken);
				}
				Assert.False(await TerminalCloseProtocol.TryRequestAsync(child.Process, TestContext.Current.CancellationToken));
				Assert.False(child.Process.HasExited);
				Assert.True(await TerminalCloseProtocol.TryRequestAsync(child.Process, TestContext.Current.CancellationToken));
				await child.Process.WaitForExitAsync(TestContext.Current.CancellationToken).WaitAsync(TimeSpan.FromSeconds(5));
				Assert.Equal(2, requests);
			}
			finally
			{
				listener.Cancel();
				try { await server; }
				catch (OperationCanceledException) when (listener.IsCancellationRequested) { }
			}
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task TerminalInterruptFallbackWaitsForTheCompleteExitGrace(bool slowInterruptCleanup)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal helper close endpoint.");
			using ToolCloseTestProcess child = new ToolCloseTestProcess();
			using CancellationTokenSource listener = new CancellationTokenSource();
			TimeSpan grace = slowInterruptCleanup ? TimeSpan.FromSeconds(2) : TimeSpan.FromMilliseconds(300);
			Stopwatch elapsed = new Stopwatch();
			TimeSpan exitGrace = TimeSpan.Zero;
			Task shutdown = Task.CompletedTask;
			bool eofRequested = false;
			bool interrupted = false;
			Task server = TerminalCloseProtocol.ListenAsync(child.Process, async (interrupt, token) =>
			{
				if (interrupt)
				{
					Assert.True(eofRequested);
					exitGrace = elapsed.Elapsed;
					interrupted = true;
					shutdown = Task.Run(async () =>
					{
						if (slowInterruptCleanup)
						{
							await Task.Delay(TimeSpan.FromMilliseconds(1250), TestContext.Current.CancellationToken);
						}
						child.Process.StandardInput.Close();
					});
				}
				else
				{
					await Task.Delay(TimeSpan.FromMilliseconds(200), token);
					elapsed.Restart();
					eofRequested = true;
				}
				return true;
			}, listener.Token);
			try
			{
				using ToolCloseProcesses processes = new ToolCloseProcesses(new[] { child.Identity });
				ToolCloseResult result = await processes.CloseAsync(null, (_, _) => throw new InvalidOperationException("The interrupt fallback must precede Force Close."),
					_ => Task.FromResult(true), NullLogger.Instance, grace, TestContext.Current.CancellationToken);
				Assert.True(result.Closed);
				Assert.True(interrupted);
				// The Windows timer can expire within one clock tick of the requested interval.
				Assert.True(exitGrace >= grace - TimeSpan.FromMilliseconds(20), "EOF must receive the complete exit grace after delivery before an interrupt.");
				Assert.True(child.Process.HasExited);
			}
			finally
			{
				listener.Cancel();
				try
				{
					await shutdown.WaitAsync(TimeSpan.FromSeconds(5), TestContext.Current.CancellationToken);
				}
				finally
				{
					try { await server; }
					catch (OperationCanceledException) when (listener.IsCancellationRequested) { }
				}
			}
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task DeliveredTerminalRequestRetainsItsExitGraceWhenAcknowledgementIsLost(bool disconnectAcknowledgement)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal helper close endpoint.");
			using ToolCloseTestProcess child = new ToolCloseTestProcess();
			using CancellationTokenSource listener = new CancellationTokenSource();
			TaskCompletionSource received = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TimeSpan grace = TimeSpan.FromSeconds(2);
			TimeSpan observedGrace = TimeSpan.Zero;
			Stopwatch elapsed = new Stopwatch();
			Task server = TerminalCloseProtocol.ListenAsync(child.Process, async (interrupt, token) =>
			{
				if (interrupt)
				{
					observedGrace = elapsed.Elapsed;
					return false;
				}
				elapsed.Start();
				received.SetResult();
				if (disconnectAcknowledgement)
				{
					throw new IOException("Simulate losing the acknowledgement after delivery.");
				}
				await Task.Delay(750, token);
				return true;
			}, listener.Token);
			try
			{
				using ToolCloseProcesses processes = new ToolCloseProcesses(new[] { child.Identity });
				Task<ToolCloseResult> close = processes.CloseAsync(null, (_, _) => Task.FromResult(false),
					_ => Task.FromResult(true), NullLogger.Instance, grace, TestContext.Current.CancellationToken);
				await received.Task.WaitAsync(TimeSpan.FromSeconds(5), TestContext.Current.CancellationToken);
				Assert.False((await close.WaitAsync(TimeSpan.FromSeconds(5), TestContext.Current.CancellationToken)).Closed);
				// The grace timer uses the coarse system tick, so it can fire slightly before the stopwatch reaches the full period.
				Assert.True(observedGrace >= grace - TimeSpan.FromMilliseconds(100), "A delivered request must receive the complete exit grace before an interrupt.");
				Assert.False(child.Process.HasExited, "Acknowledgement timeout must retain the actual process exit wait.");
				child.Process.StandardInput.Close();
				await child.Process.WaitForExitAsync(TestContext.Current.CancellationToken).WaitAsync(TimeSpan.FromSeconds(5));
				Assert.True(child.Process.HasExited);
			}
			finally
			{
				listener.Cancel();
				try { await server; }
				catch (OperationCanceledException) when (listener.IsCancellationRequested) { }
			}
		}

		[Fact]
		public async Task MissingTerminalEndpointDoesNotStarveAnotherApplicationCloseRequest()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal helper close endpoint.");
			using ToolCloseTestProcess missing = new ToolCloseTestProcess();
			using ToolCloseTestProcess missingSecond = new ToolCloseTestProcess();
			using ToolCloseTestProcess missingThird = new ToolCloseTestProcess();
			using ToolCloseTestProcess missingFourth = new ToolCloseTestProcess();
			using ToolCloseTestProcess reachable = new ToolCloseTestProcess();
			using CancellationTokenSource listener = new CancellationTokenSource();
			int requests = 0;
			Stopwatch elapsed = new Stopwatch();
			TimeSpan requestDelay = TimeSpan.MaxValue;
			Task server = TerminalCloseProtocol.ListenAsync(reachable.Process, _ =>
			{
				requestDelay = elapsed.Elapsed;
				requests++;
				reachable.Process.StandardInput.Close();
				return Task.FromResult(true);
			}, listener.Token);
			try
			{
				using ToolCloseProcesses processes = new ToolCloseProcesses(new[] { missing.Identity, missingSecond.Identity, missingThird.Identity, missingFourth.Identity, reachable.Identity });
				elapsed.Start();
				ToolCloseResult result = await processes.CloseAsync(null, (_, _) => Task.FromResult(false), _ => Task.FromResult(true),
					NullLogger.Instance, gracePeriod: TimeSpan.FromMilliseconds(200), cancellationToken: TestContext.Current.CancellationToken);
				Assert.Equal(1, requests);
				Assert.True(requestDelay < TimeSpan.FromSeconds(1), "A reachable request must arrive before the four missing endpoints can time out sequentially.");
				await reachable.Process.WaitForExitAsync(TestContext.Current.CancellationToken).WaitAsync(TimeSpan.FromSeconds(5));
				Assert.False(result.Closed);
				Assert.False(missing.Process.HasExited, "Force Close refusal must preserve the process without an endpoint.");
			}
			finally
			{
				listener.Cancel();
				try { await server; }
				catch (OperationCanceledException) when (listener.IsCancellationRequested) { }
			}
		}

		[Fact]
		public async Task CooperativeTerminalWaitsForItsStartingCloseEndpoint()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal helper close endpoint.");
			using ToolCloseTestProcess child = new ToolCloseTestProcess();
			using CancellationTokenSource listener = new CancellationTokenSource();
			Task<bool> request = TerminalCloseProtocol.TryRequestAsync(child.Process, TestContext.Current.CancellationToken);
			Assert.False(request.IsCompleted, "A Close request must wait while its starting endpoint is unavailable.");
			Task server = TerminalCloseProtocol.ListenAsync(child.Process, _ =>
			{
				child.Process.StandardInput.Close();
				return Task.FromResult(true);
			}, listener.Token);
			try
			{
				Assert.True(await request);
				await child.Process.WaitForExitAsync(TestContext.Current.CancellationToken).WaitAsync(TimeSpan.FromSeconds(5));
			}
			finally
			{
				listener.Cancel();
				try { await server; }
				catch (OperationCanceledException) when (listener.IsCancellationRequested) { }
			}
		}

		[Fact]
		public async Task CooperativeTerminalConnectionHonorsCallerCancellation()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal helper close endpoint.");
			using ToolCloseTestProcess child = new ToolCloseTestProcess();
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			Task<bool> request = TerminalCloseProtocol.TryRequestAsync(child.Process, cancellation.Token);
			cancellation.Cancel();
			await Assert.ThrowsAnyAsync<OperationCanceledException>(async () => await request);
			Assert.False(child.Process.HasExited);
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public async Task CooperativeTerminalUsesTheSharedCloseWorkflowAndDefersWhenExitIsDeclined(bool acceptsClose)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal helper close endpoint.");
			using ToolCloseTestProcess child = new ToolCloseTestProcess();
			using CancellationTokenSource listener = new CancellationTokenSource();
			int requests = 0;
			Task server = TerminalCloseProtocol.ListenAsync(child.Process, _ =>
			{
				requests++;
				if (acceptsClose)
				{
					child.Process.StandardInput.Close();
				}
				return Task.FromResult(true);
			}, listener.Token);
			try
			{
				using ToolCloseProcesses processes = new ToolCloseProcesses(new[] { child.Identity });
				int confirmations = 0;
				ToolCloseResult result = await processes.CloseAsync(null, (_, _) =>
				{
					confirmations++;
					return Task.FromResult(false);
				}, _ => Task.FromResult(true), NullLogger.Instance, gracePeriod: TimeSpan.FromSeconds(1));
				Assert.Equal(1, requests);
				Assert.Equal(acceptsClose, result.Closed);
				Assert.Equal(acceptsClose ? 0 : 1, confirmations);
				Assert.Equal(acceptsClose, child.Process.HasExited);
			}
			finally
			{
				listener.Cancel();
				try { await server; }
				catch (OperationCanceledException) when (listener.IsCancellationRequested) { }
			}
		}

		[Fact]
		public async Task RejectedTerminalEofStillReceivesItsDeclaredInterruptFallback()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows terminal helper close endpoint.");
			using ToolCloseTestProcess child = new ToolCloseTestProcess();
			using CancellationTokenSource listener = new CancellationTokenSource();
			List<bool> requests = new List<bool>();
			Task server = TerminalCloseProtocol.ListenAsync(child.Process, (interrupt, _) =>
			{
				requests.Add(interrupt);
				if (interrupt)
				{
					child.Process.StandardInput.Close();
				}
				return Task.FromResult(interrupt);
			}, listener.Token);
			try
			{
				using ToolCloseProcesses processes = new ToolCloseProcesses(new[] { child.Identity });
				ToolCloseResult result = await processes.CloseAsync(null, (_, _) => throw new InvalidOperationException("A supported interrupt must be attempted before Force Close."),
					_ => Task.FromResult(true), NullLogger.Instance, TimeSpan.FromSeconds(1), TestContext.Current.CancellationToken);
				Assert.True(result.Closed);
				Assert.True(child.Process.HasExited);
				Assert.Equal(new[] { false, true }, requests);
			}
			finally
			{
				listener.Cancel();
				try { await server; }
				catch (OperationCanceledException) when (listener.IsCancellationRequested) { }
			}
		}

		[Fact]
		public Task NativeWindowAcceptsTheDefaultCloseMainWindowRequest()
			=> VerifyNativeWindowCloseAsync("exit", null);

		[Fact]
		public Task NativeWindowClosesWhenAnAcknowledgedTerminalShortcutDoesNotExit()
			=> VerifyNativeWindowCloseAsync("exit", null, terminalAcknowledges: true);

		[Theory]
		[InlineData("hidden", ToolCloseReason.WindowUnavailable)]
		[InlineData("hide", ToolCloseReason.StillRunning)]
		public Task NativeWindowLeavesTheApplicationRunningWhenForceIsDeclined(string behavior, ToolCloseReason expectedReason)
			=> VerifyNativeWindowCloseAsync(behavior, expectedReason);

		async Task VerifyNativeWindowCloseAsync(string behavior, ToolCloseReason? expectedReason, bool terminalAcknowledges = false)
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
			using CancellationTokenSource listener = new CancellationTokenSource();
			Task endpoint = Task.CompletedTask;
			int terminalRequests = 0;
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
				if (terminalAcknowledges)
				{
					endpoint = TerminalCloseProtocol.ListenAsync(child, _ =>
					{
						Interlocked.Increment(ref terminalRequests);
						return Task.FromResult(true);
					}, listener.Token);
				}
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
					gracePeriod: expectedReason == null ? terminalAcknowledges ? TimeSpan.FromSeconds(1) : null : TimeSpan.FromMilliseconds(250));
				Assert.Equal(expectedReason == null, result.Closed);
				Assert.Equal(expectedReason == null, child.HasExited);
				Assert.Equal(expectedReason == null ? 0 : 1, prompts);
				Assert.Equal(terminalAcknowledges ? 1 : 0, Volatile.Read(ref terminalRequests));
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
				listener.Cancel();
				try { await endpoint; }
				catch (OperationCanceledException) when (listener.IsCancellationRequested) { }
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

		internal ToolCloseTestProcess(string? executablePath = null, IReadOnlyList<string>? arguments = null)
		{
			ProcessStartInfo start = new ProcessStartInfo(executablePath ?? (OperatingSystem.IsWindows() ? Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System), "findstr.exe") : "/bin/cat"))
			{
				CreateNoWindow = true,
				UseShellExecute = false,
				RedirectStandardInput = true,
				RedirectStandardOutput = true,
				RedirectStandardError = true,
			};
			if (arguments != null)
			{
				foreach (string argument in arguments)
				{
					start.ArgumentList.Add(argument);
				}
			}
			else if (OperatingSystem.IsWindows())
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
				else
				{
					// Until the loader initializes the child, MainModule can be unreadable or name ntdll.dll rather than its
					// executable, and the close workflow would see a different application.
					string? imageName = Path.GetFileName(ProcessUtils.GetProcessImageName(Process.Id));
					Stopwatch readiness = Stopwatch.StartNew();
					while (!String.Equals(Path.GetFileName(TryGetMainModulePath(Process)), imageName, StringComparison.OrdinalIgnoreCase))
					{
						if (readiness.Elapsed > TimeSpan.FromSeconds(5))
						{
							throw new InvalidOperationException("The disposable close fixture's main module never named its executable.");
						}
						Thread.Sleep(1);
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

		static string? TryGetMainModulePath(Process process)
		{
			try
			{
				return process.MainModule?.FileName;
			}
			catch (Win32Exception)
			{
				return null;
			}
		}
	}
}
