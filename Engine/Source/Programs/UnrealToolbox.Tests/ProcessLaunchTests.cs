// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Exercises the real process-launch path (<see cref="ProcessRunner"/> + the launch blocks and handles)
	/// against the platform command shell: output capture, exit codes as results, containment, and start-failure mapping.
	/// </summary>
	public class ProcessLaunchTests
	{
		[Theory]
		[InlineData("")]
		[InlineData("shell:AppsFolder\\OpenAI.Codex_2p2nqsd0c76g0!App")]
		[InlineData("OpenAI.Codex_2p2nqsd0c76g0!App\n")]
		[InlineData("OpenAI.Codex_2p2nqsd0c76g0!App!Other")]
		[InlineData("OpenAI.Codex_2p2nqsd0c76g0!../App")]
		public void WindowsPackageLaunchRejectsMalformedActivationIdentities(string identity)
			=> Assert.Throws<ArgumentException>(() => new WindowsPackagedApplicationLaunch(identity, Array.Empty<string>()));

		[Fact]
		public void WindowsPackageActivationRejectsArgumentsThatWouldBeTruncatedByTheNativeApi()
			=> Assert.Throws<ArgumentException>(() => new WindowsPackagedApplicationLaunch("OpenAI.Codex_2p2nqsd0c76g0!App", new[] { "before\0after" }));

		[Fact]
		public void WindowsPackageActivationPreservesNativeArgumentBoundaries()
		{
			Assert.SkipWhen(!OperatingSystem.IsWindows(), "Windows argument parsing requires Windows.");
			string[] arguments = { "", "plain", "two words", "a\tb", "a\"b", @"C:\path with spaces\", @"trailing\", "\\\"", "line\nbreak", "\"quoted\"", "--flag=two words" };
			WindowsPackagedApplicationLaunch launch = new WindowsPackagedApplicationLaunch("OpenAI.Codex_2p2nqsd0c76g0!App", arguments);
			IntPtr parsed = CommandLineToArgvW("\"app.exe\" " + launch.CommandLine, out int count);
			Assert.NotEqual(IntPtr.Zero, parsed);
			try
			{
				Assert.Equal(arguments.Length + 1, count);
				for (int index = 0; index < arguments.Length; index++)
				{
					Assert.Equal(arguments[index], Marshal.PtrToStringUni(Marshal.ReadIntPtr(parsed, (index + 1) * IntPtr.Size)));
				}
			}
			finally
			{
				LocalFree(parsed);
			}
		}

		[Fact]
		public void WindowsPackageActivationMapsAnUnregisteredEntryToAStartFailure()
		{
			Assert.SkipWhen(!OperatingSystem.IsWindows(), "Windows package activation requires Windows.");
			ProcessRunner runner = new ProcessRunner();
			WindowsPackagedApplicationLaunch launch = new WindowsPackagedApplicationLaunch("UnrealToolbox.Missing.TestPackage_0123456789abc!App", Array.Empty<string>());
			ProcessStartException exception = Assert.Throws<ProcessStartException>(() => runner.Start(launch));
			Assert.IsType<COMException>(exception.InnerException);
		}

		[DllImport("shell32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
		static extern IntPtr CommandLineToArgvW(string commandLine, out int count);

		[DllImport("kernel32.dll")]
		static extern IntPtr LocalFree(IntPtr memory);

		sealed class FailingHandleLaunch : BclProcessLaunch, IAwaitableLaunchBlock
		{
			readonly string _executable;
			readonly IReadOnlyList<string> _arguments;

			public int ProcessId { get; private set; }

			public FailingHandleLaunch(string executable, IReadOnlyList<string> arguments)
			{
				_executable = executable;
				_arguments = arguments;
			}

			protected override void ConfigureStartInfo(ProcessStartInfo startInfo)
			{
				startInfo.FileName = _executable;
				foreach (string argument in _arguments)
				{
					startInfo.ArgumentList.Add(argument);
				}
				startInfo.UseShellExecute = false;
			}

			IAwaitableProcessHandle IAwaitableLaunchBlock.Launch()
				=> LaunchCore<IAwaitableProcessHandle>(process =>
				{
					ProcessId = process.Id;
					throw new InvalidOperationException("Handle construction failed.");
				});
		}

		static (string Executable, string[] Arguments) ShellCommand(string command)
			=> OperatingSystem.IsWindows()
				? (Environment.GetEnvironmentVariable("ComSpec") ?? "cmd.exe", new[] { "/c", command })
				: ("/bin/sh", new[] { "-c", command });

		static (string Executable, string[] Arguments) VerboseShellCommand()
		{
			const string Line = "012345678901234567890123456789012345678901234567890123456789";
			string command = OperatingSystem.IsWindows()
				? $"for /L %i in (1,1,40000) do @echo {Line}"
				: $"i=0; while [ $i -lt 40000 ]; do echo {Line}; i=$((i+1)); done";
			return ShellCommand(command);
		}

		static List<string> CollectingList(out MergedOutputBlock pipe)
		{
			List<string> lines = new List<string>();
			pipe = new MergedOutputBlock(line => { lock (lines) { lines.Add(line); } });
			return lines;
		}

		static async Task<(IAwaitableProcessHandle Handle, CancellationTokenSource? PumpLifetime, Task<int> Wait)> CreateHandleWaitingOnIncompletePumpAsync(bool contained, CancellationToken ct)
		{
			(string executable, string[] arguments) = ShellCommand("exit 0");
			if (!contained)
			{
				ProcessStartInfo startInfo = new ProcessStartInfo(executable) { UseShellExecute = false };
				foreach (string argument in arguments)
				{
					startInfo.ArgumentList.Add(argument);
				}
				Process process = Process.Start(startInfo) ?? throw new InvalidOperationException("Test process did not start.");
				await process.WaitForExitAsync();
				CancellationTokenSource pumpLifetime = new CancellationTokenSource();
				BclAwaitableProcessHandle handle = new BclAwaitableProcessHandle(process, Task.Delay(Timeout.InfiniteTimeSpan, pumpLifetime.Token));
				Task<int> wait = handle.WaitForExitAsync(ct);
				try
				{
					Assert.False(wait.IsCompleted, "The exited process must remain blocked on its incomplete output pump.");
					return (handle, pumpLifetime, wait);
				}
				catch
				{
					await pumpLifetime.CancelAsync();
					pumpLifetime.Dispose();
					await handle.DisposeAsync();
					throw;
				}
			}

			ManagedProcessGroup group = new ManagedProcessGroup(killOnJobClose: true);
			CancellationTokenSource cts = new CancellationTokenSource();
			ContainedProcessHandle? containedHandle = null;
			try
			{
				ManagedProcess process = new ManagedProcess(
					group,
					executable,
					CommandLineArguments.Join(arguments),
					workingDirectory: null,
					environment: null,
					ProcessPriorityClass.Normal,
					flags: ManagedProcessFlags.MergeOutputPipes);
				containedHandle = new ContainedProcessHandle(group, process, Task.Delay(Timeout.InfiniteTimeSpan, cts.Token), cts, processExit: Task.CompletedTask);
				Task<int> wait = containedHandle.WaitForExitAsync(ct);
				Assert.False(wait.IsCompleted, "The exited process must remain blocked on its incomplete output pump.");
				return (containedHandle, null, wait);
			}
			catch
			{
				if (containedHandle != null)
				{
					await containedHandle.DisposeAsync();
				}
				else
				{
					cts.Dispose();
					group.Dispose();
				}
				throw;
			}
		}

		static async Task CleanupBlockedPumpHandleAsync(IAwaitableProcessHandle handle, CancellationTokenSource? pumpLifetime, Task<int> wait)
		{
			if (pumpLifetime != null)
			{
				await pumpLifetime.CancelAsync();
				pumpLifetime.Dispose();
			}
			await handle.DisposeAsync();
			_ = await Record.ExceptionAsync(async () => { _ = await wait; });
		}

		[Fact]
		public void ConcreteLaunchBlocks_doNotExposeRunnerBypass()
		{
			Type[] launchTypes =
			{
				typeof(DetachedLaunch),
				typeof(CapturedLaunch),
				typeof(ShellOpenLaunch),
				typeof(ElevatedLaunch),
				typeof(ContainedLaunch),
			};

			foreach (Type launchType in launchTypes)
			{
				Assert.Null(launchType.GetMethod("Launch", BindingFlags.Instance | BindingFlags.Public));
			}
		}

		[Fact]
		public async Task CapturedLaunch_capturesOutput_andZeroExit()
		{
			List<string> lines = CollectingList(out MergedOutputBlock pipe);
			(string executable, string[] arguments) = ShellCommand("echo hello-captured");
			CapturedLaunch launch = new CapturedLaunch(executable, arguments) { Output = pipe };

			IProcessRunner runner = new ProcessRunner();
			await using IAwaitableProcessHandle handle = runner.Start(launch);
			int exit = await handle.WaitForExitAsync(CancellationToken.None);

			Assert.Equal(0, exit);
			Assert.Contains(lines, l => l.Contains("hello-captured", StringComparison.Ordinal));
		}

		[Fact]
		public async Task CapturedLaunch_nonZeroExit_isResultNotException()
		{
			(string executable, string[] arguments) = ShellCommand("exit 3");
			CapturedLaunch launch = new CapturedLaunch(executable, arguments);

			IProcessRunner runner = new ProcessRunner();
			await using IAwaitableProcessHandle handle = runner.Start(launch);

			Assert.Equal(3, await handle.WaitForExitAsync(CancellationToken.None));
		}

		[Fact]
		public async Task CapturedLaunch_throwingOutputTarget_failsWaitWithoutHanging()
		{
			InvalidOperationException expected = new InvalidOperationException("Output target failed.");
			MergedOutputBlock output = new MergedOutputBlock(_ => throw expected);
			(string executable, string[] arguments) = ShellCommand("echo callback-failure");
			CapturedLaunch launch = new CapturedLaunch(executable, arguments) { Output = output };

			IProcessRunner runner = new ProcessRunner();
			await using IAwaitableProcessHandle handle = runner.Start(launch);
			InvalidOperationException actual = await Assert.ThrowsAsync<InvalidOperationException>(
				() => handle.WaitForExitAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5)));

			Assert.Same(expected, actual);
		}

		[Fact]
		public async Task CapturedLaunch_concurrentDisposeCallersWaitForInFlightOutputDelivery()
		{
			TaskCompletionSource deliveryStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseDelivery = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			MergedOutputBlock output = new MergedOutputBlock(_ =>
			{
				deliveryStarted.TrySetResult();
				releaseDelivery.Task.GetAwaiter().GetResult();
			});
			(string executable, string[] arguments) = ShellCommand("echo disposal-callback");
			CapturedLaunch launch = new CapturedLaunch(executable, arguments) { Output = output };

			IProcessRunner runner = new ProcessRunner();
			IAwaitableProcessHandle handle = runner.Start(launch);
			try
			{
				await deliveryStarted.Task.WaitAsync(TimeSpan.FromSeconds(5));
				Task firstDispose = handle.DisposeAsync().AsTask();
				Task secondDispose = handle.DisposeAsync().AsTask();
				await Task.Delay(TimeSpan.FromMilliseconds(100));
				Assert.False(firstDispose.IsCompleted, "Disposal must wait for an output delivery already in progress.");
				Assert.False(secondDispose.IsCompleted, "Concurrent disposal must await the same in-progress teardown.");

				releaseDelivery.TrySetResult();
				await Task.WhenAll(firstDispose, secondDispose).WaitAsync(TimeSpan.FromSeconds(5));
			}
			finally
			{
				releaseDelivery.TrySetResult();
				await handle.DisposeAsync();
			}
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task WaitCancellation_includesOutputPumpJoin(bool contained)
		{
			using CancellationTokenSource cts = new CancellationTokenSource();
			(IAwaitableProcessHandle handle, CancellationTokenSource? pumpLifetime, Task<int> wait) = await CreateHandleWaitingOnIncompletePumpAsync(contained, cts.Token);
			try
			{
				cts.Cancel();
				await Assert.ThrowsAnyAsync<OperationCanceledException>(() => wait.WaitAsync(TimeSpan.FromSeconds(5)));
			}
			finally
			{
				await CleanupBlockedPumpHandleAsync(handle, pumpLifetime, wait);
			}
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task Dispose_cancelsWaitDuringOutputPumpJoin(bool contained)
		{
			(IAwaitableProcessHandle handle, CancellationTokenSource? pumpLifetime, Task<int> wait) = await CreateHandleWaitingOnIncompletePumpAsync(contained, CancellationToken.None);
			try
			{
				await handle.DisposeAsync().AsTask().WaitAsync(TimeSpan.FromSeconds(5));
				await Assert.ThrowsAnyAsync<OperationCanceledException>(() => wait.WaitAsync(TimeSpan.FromSeconds(5)));
			}
			finally
			{
				await CleanupBlockedPumpHandleAsync(handle, pumpLifetime, wait);
			}
		}

		[Fact]
		public async Task CapturedWaitStartedAfterDispose_throwsObjectDisposed()
		{
			(string executable, string[] arguments) = ShellCommand("exit 0");
			IProcessRunner runner = new ProcessRunner();
			IAwaitableProcessHandle handle = runner.Start(new CapturedLaunch(executable, arguments));

			await handle.DisposeAsync();
			ObjectDisposedException exception = await Assert.ThrowsAsync<ObjectDisposedException>(
				() => handle.WaitForExitAsync(CancellationToken.None));

			Assert.Equal(nameof(BclAwaitableProcessHandle), exception.ObjectName);
		}

		[Fact]
		public async Task CapturedLaunchCanceledWaitAndDisposalLeaveOwnerProcessAlive()
		{
			string directory = Path.Combine(Path.GetTempPath(), "ToolboxOwnerProcess-" + Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(directory);
			string started = Path.Combine(directory, "started.txt");
			string release = Path.Combine(directory, "continue.txt");
			string completion = Path.Combine(directory, "completed.txt");
			string script = OperatingSystem.IsWindows() ? "owner.cmd" : "owner.sh";
			File.WriteAllText(Path.Combine(directory, script), OperatingSystem.IsWindows()
				? "@echo off\r\necho started>started.txt\r\nfor /l %%i in (1,1,20) do (\r\nif exist continue.txt goto complete\r\nping 127.0.0.1 -n 2 >nul\r\n)\r\nexit /b 2\r\n:complete\r\necho survived>completed.tmp\r\nmove /y completed.tmp completed.txt >nul\r\n"
				: "printf started > started.txt\ni=0\nwhile [ ! -f continue.txt ] && [ $i -lt 20 ]; do sleep 1; i=$((i+1)); done\nprintf survived > completed.tmp\nmv completed.tmp completed.txt\n");
			(string executable, string[] arguments) = ShellCommand(OperatingSystem.IsWindows() ? Path.Combine(directory, script) : "sh " + script);
			static async Task WaitForMarkerAsync(string path)
			{
				Stopwatch elapsed = Stopwatch.StartNew();
				while (!File.Exists(path) && elapsed.Elapsed < TimeSpan.FromSeconds(10))
				{
					await Task.Delay(25);
				}
			}
			try
			{
				IProcessRunner runner = new ProcessRunner();
				await using IAwaitableProcessHandle handle = runner.Start(new CapturedLaunch(executable, arguments, new DirectoryReference(directory)));
				using CancellationTokenSource cancellation = new CancellationTokenSource();
				Task<int> wait = handle.WaitForExitAsync(cancellation.Token);
				await WaitForMarkerAsync(started);
				Assert.True(File.Exists(started), "The owner process must start before its wait is canceled.");
				Assert.False(wait.IsCompleted);
				cancellation.Cancel();
				await Assert.ThrowsAnyAsync<OperationCanceledException>(() => wait);
				await handle.DisposeAsync();
				File.WriteAllText(release, "continue");
				await WaitForMarkerAsync(completion);
				Assert.True(File.Exists(completion), "The owner process must finish after its wait and handle are released.");
				Assert.Equal("survived", File.ReadAllText(completion).Trim());
			}
			finally
			{
				File.WriteAllText(release, "continue");
				await WaitForMarkerAsync(completion);
				Directory.Delete(directory, recursive: true);
			}
		}

		[Fact]
		public async Task ContainedLaunch_capturesOutput_andZeroExit()
		{
			List<string> lines = CollectingList(out MergedOutputBlock pipe);
			(string executable, string[] arguments) = ShellCommand("echo hello-contained");
			ContainedLaunch launch = new ContainedLaunch(executable, arguments) { Output = pipe };

			IProcessRunner runner = new ProcessRunner();
			await using IAwaitableProcessHandle handle = runner.Start(launch);
			int exit = await handle.WaitForExitAsync(CancellationToken.None);

			Assert.Equal(0, exit);
			Assert.Contains(lines, l => l.Contains("hello-contained", StringComparison.Ordinal));
		}

		[Fact]
		public async Task ContainedLaunch_can_close_stdin_for_an_unattended_child()
		{
			List<string> lines = CollectingList(out MergedOutputBlock pipe);
			string command = OperatingSystem.IsWindows()
				? "set /p TOOLBOX_STDIN_FIXTURE= & echo stdin-finished"
				: "read toolbox_stdin_fixture; echo stdin-finished";
			(string executable, string[] arguments) = ShellCommand(command);
			ContainedLaunch launch = new ContainedLaunch(executable, arguments)
			{
				Output = pipe,
				CloseStandardInput = true,
			};
			IProcessRunner runner = new ProcessRunner();
			await using IAwaitableProcessHandle handle = runner.Start(launch);

			Assert.Equal(0, await handle.WaitForExitAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10)));
			Assert.Contains(lines, line => line.Contains("stdin-finished", StringComparison.Ordinal));
		}

		[Fact]
		public async Task ContainedLaunch_applies_environment_overrides_only_to_its_child()
		{
			string name = "TOOLBOX_PROVIDER_CHILD_" + Guid.NewGuid().ToString("N");
			string? original = Environment.GetEnvironmentVariable(name);
			string? originalPath = Environment.GetEnvironmentVariable("PATH");
			List<string> lines = new List<string>();
			MergedOutputBlock pipe = new MergedOutputBlock(line =>
			{
				if (line.StartsWith(name + "=", StringComparison.Ordinal) || line.StartsWith("PATH=", OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal))
				{
					lock (lines) { lines.Add(line.StartsWith(name + "=", StringComparison.Ordinal) ? line : "path-present"); }
				}
			});
			(string executable, string[] arguments) = OperatingSystem.IsWindows() ? ShellCommand("set") : ("/usr/bin/env", Array.Empty<string>());
			ContainedLaunch launch = new ContainedLaunch(executable, arguments)
			{
				Output = pipe, CloseStandardInput = true,
				EnvironmentOverrides = new Dictionary<string, string?> { [name] = "gateway-child", ["PATH"] = null },
			};
			await using IAwaitableProcessHandle handle = new ProcessRunner().Start(launch);
			Assert.Equal(0, await handle.WaitForExitAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10)));
			Assert.Equal(new[] { name + "=gateway-child" }, lines);
			Assert.Equal(original, Environment.GetEnvironmentVariable(name));
			Assert.Equal(originalPath, Environment.GetEnvironmentVariable("PATH"));
		}

		[Fact]
		public async Task ContainedLaunch_withoutOutput_drainsVerboseChild()
		{
			(string executable, string[] arguments) = VerboseShellCommand();
			ContainedLaunch launch = new ContainedLaunch(executable, arguments);

			IProcessRunner runner = new ProcessRunner();
			await using IAwaitableProcessHandle handle = runner.Start(launch);

			Assert.Equal(0, await handle.WaitForExitAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10)));
		}

		[Fact]
		public async Task ContainedLaunch_throwingOutputTarget_failsWaitAfterDraining()
		{
			InvalidOperationException expected = new InvalidOperationException("Output target failed.");
			MergedOutputBlock output = new MergedOutputBlock(_ => throw expected);
			(string executable, string[] arguments) = VerboseShellCommand();
			ContainedLaunch launch = new ContainedLaunch(executable, arguments) { Output = output };

			IProcessRunner runner = new ProcessRunner();
			await using IAwaitableProcessHandle handle = runner.Start(launch);
			InvalidOperationException actual = await Assert.ThrowsAsync<InvalidOperationException>(
				() => handle.WaitForExitAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10)));

			Assert.Same(expected, actual);
		}

		[Fact]
		public async Task ContainedLaunch_splitOutput_deliversEachStreamToItsOwnTarget()
		{
			List<OutputLine> stdOut = new List<OutputLine>();
			List<OutputLine> stdErr = new List<OutputLine>();
			SplitOutputBlock split = new SplitOutputBlock(
				line => { lock (stdOut) { stdOut.Add(line); } },
				line => { lock (stdErr) { stdErr.Add(line); } });
			string command = OperatingSystem.IsWindows()
				? "echo split-out & echo split-err 1>&2"
				: "echo split-out; echo split-err >&2";
			(string executable, string[] arguments) = ShellCommand(command);
			ContainedLaunch launch = new ContainedLaunch(executable, arguments) { Output = split };

			IProcessRunner runner = new ProcessRunner();
			await using IAwaitableProcessHandle handle = runner.Start(launch);
			int exit = await handle.WaitForExitAsync(CancellationToken.None);

			Assert.Equal(0, exit);
			Assert.Contains(stdOut, l => l.Text.Contains("split-out", StringComparison.Ordinal) && l.Source == OutputSource.StdOut);
			Assert.Contains(stdErr, l => l.Text.Contains("split-err", StringComparison.Ordinal) && l.Source == OutputSource.StdErr);
			Assert.DoesNotContain(stdOut, l => l.Text.Contains("split-err", StringComparison.Ordinal));
			Assert.DoesNotContain(stdErr, l => l.Text.Contains("split-out", StringComparison.Ordinal));
		}

		[Fact]
		public void Start_missingExecutable_throwsProcessStartException()
		{
			string executable = Path.Combine(Path.GetTempPath(), Guid.NewGuid().ToString("N"), "nope");
			CapturedLaunch launch = new CapturedLaunch(executable, Array.Empty<string>());
			IProcessRunner runner = new ProcessRunner();

			Assert.Throws<ProcessStartException>(() => runner.Start(launch));
		}

		[Fact]
		public void HandleConstructionFailure_terminatesStartedProcess()
		{
			string command = OperatingSystem.IsWindows() ? "ping -n 60 127.0.0.1 > nul" : "sleep 60";
			(string executable, string[] arguments) = ShellCommand(command);
			FailingHandleLaunch launch = new FailingHandleLaunch(executable, arguments);
			IProcessRunner runner = new ProcessRunner();

			InvalidOperationException failure = Assert.Throws<InvalidOperationException>(() => runner.Start(launch));
			Assert.Equal("Handle construction failed.", failure.Message);

			Process? startedProcess = null;
			try
			{
				try
				{
					startedProcess = Process.GetProcessById(launch.ProcessId);
				}
				catch (ArgumentException)
				{
				}

				Assert.True(startedProcess == null || startedProcess.WaitForExit(100), "A process whose handle construction failed must not remain running.");
			}
			finally
			{
				if (startedProcess != null)
				{
					if (!startedProcess.HasExited)
					{
						startedProcess.Kill(entireProcessTree: true);
						startedProcess.WaitForExit();
					}
					startedProcess.Dispose();
				}
			}
		}

		[Fact]
		public void Start_emptyExecutable_preservesStartFailure()
		{
			CapturedLaunch launch = new CapturedLaunch(String.Empty, Array.Empty<string>());
			IProcessRunner runner = new ProcessRunner();

			ProcessStartException failure = Assert.Throws<ProcessStartException>(() => runner.Start(launch));

			Assert.IsType<InvalidOperationException>(failure.InnerException);
		}

		[Fact]
		public void ElevatedLaunch_userDeclinedUac_isCancellation()
		{
			ProcessStartInfo startInfo = new ProcessStartInfo("installer.exe")
			{
				UseShellExecute = true,
				Verb = "runas",
			};
			Win32Exception declined = new Win32Exception(1223);

			OperationCanceledException cancellation = Assert.IsType<OperationCanceledException>(
				BclProcessLaunch.CreateStartException(startInfo, declined));

			Assert.Same(declined, cancellation.InnerException);
		}

		[Fact]
		public void ContainedLaunch_missingExecutable_preservesNotFoundCause()
		{
			string executable = Path.Combine(Path.GetTempPath(), Guid.NewGuid().ToString("N"), "nope");
			ContainedLaunch launch = new ContainedLaunch(executable, Array.Empty<string>());
			IProcessRunner runner = new ProcessRunner();

			ProcessNotFoundException failure = Assert.Throws<ProcessNotFoundException>(() => runner.Start(launch));

			Assert.Equal(executable, failure.Executable);
			Assert.IsAssignableFrom<Win32Exception>(failure.InnerException);
		}

		[Fact]
		public void ContainedLaunch_nonExecutablePath_preservesStartFailure()
		{
			string executable = Directory.CreateTempSubdirectory().FullName;
			try
			{
				ContainedLaunch launch = new ContainedLaunch(executable, Array.Empty<string>());
				IProcessRunner runner = new ProcessRunner();

				ProcessStartException failure = Assert.Throws<ProcessStartException>(() => runner.Start(launch));

				Assert.IsNotType<ProcessNotFoundException>(failure);
				Assert.IsAssignableFrom<Win32Exception>(failure.InnerException);
			}
			finally
			{
				Directory.Delete(executable);
			}
		}

		[Fact]
		public async Task ContainedDispose_concurrentCallersAwaitSharedTeardown()
		{
			(string executable, string[] arguments) = ShellCommand("exit 0");
			ManagedProcessGroup group = new ManagedProcessGroup(killOnJobClose: true);
			CancellationTokenSource cts = new CancellationTokenSource();
			TaskCompletionSource releasePump = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			ContainedProcessHandle? handle = null;
			try
			{
				ManagedProcess process = new ManagedProcess(
					group,
					executable,
					CommandLineArguments.Join(arguments),
					workingDirectory: null,
					environment: null,
					ProcessPriorityClass.Normal,
					flags: ManagedProcessFlags.MergeOutputPipes);
				handle = new ContainedProcessHandle(group, process, releasePump.Task, cts);

				Task firstDispose = handle.DisposeAsync().AsTask();
				Task secondDispose = handle.DisposeAsync().AsTask();

				Assert.False(firstDispose.IsCompleted);
				Assert.False(secondDispose.IsCompleted);

				releasePump.TrySetResult();
				await Task.WhenAll(firstDispose, secondDispose).WaitAsync(TimeSpan.FromSeconds(5));
			}
			finally
			{
				releasePump.TrySetResult();
				if (handle != null)
				{
					await handle.DisposeAsync();
				}
				else
				{
					cts.Dispose();
					group.Dispose();
				}
			}
		}

		[Fact]
		public async Task Dispose_isIdempotent()
		{
			(string executable, string[] arguments) = ShellCommand("exit 0");
			ContainedLaunch launch = new ContainedLaunch(executable, arguments);
			IProcessRunner runner = new ProcessRunner();
			await using IAwaitableProcessHandle handle = runner.Start(launch);
			await handle.WaitForExitAsync(CancellationToken.None);

			await handle.DisposeAsync();
			await handle.DisposeAsync();   // second dispose must not throw
		}
	}
}
