// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.Json;
using System.Threading.Tasks;
using Xunit;

namespace UnrealToolbox.Tests
{
	[CollectionDefinition("Terminal console integration", DisableParallelization = true)]
	public sealed class TerminalIntegrationCollection
	{
	}

	/// <summary>Opt-in Windows console tests. All console attachment lives in disposable fixture processes.</summary>
	[Collection("Terminal console integration")]
	[Trait("Category", "TerminalIntegration")]
	public sealed class TerminalIntegrationTests
	{
		readonly ITestOutputHelper _output;

		public TerminalIntegrationTests(ITestOutputHelper output) => _output = output;

		static void RequireIntegrationEnvironment()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Native terminal integration requires Windows.");
			Assert.SkipUnless(!String.IsNullOrEmpty(Environment.GetEnvironmentVariable("UNREAL_TOOLBOX_TERMINAL_HELPER")),
				"Opt in with UNREAL_TOOLBOX_TERMINAL_HELPER and UNREAL_TOOLBOX_TERMINAL_RECORDER, or use RunTerminalLaunchSmokeTest.ps1.");
		}

		[Theory]
		[InlineData("desktop", false)]
		[InlineData("attached", false)]
		[InlineData("desktop", true)]
		public async Task NativeArgumentsAndConsoleSurviveParentExitAsync(string consoleKind, bool terminateParent)
		{
			RequireIntegrationEnvironment();
			await using ConsoleSession session = new ConsoleSession(_output, "parent-" + consoleKind);
			string recordFile = Path.Combine(session.Directory, "native.bin");
			string[] arguments = { "--record", recordFile, "", " ", "two words", "a\"b", "trailing\\", "雪", "&|<>^%PATH%!x!", "--", "--help", "--executable", "$(ProjectFile)" };
			if (terminateParent)
			{
				arguments = arguments.Append("--interrupt").ToArray();
			}
			ParentLaunch launch = await session.StartAsync(consoleKind, session.Recorder, session.Directory, arguments);
			NativeObservation observed = await session.ReadObservationAsync(recordFile);
			Assert.Equal(arguments, observed.Arguments);
			Assert.Equal(session.Directory, observed.WorkingDirectory);
			Assert.NotEqual(0UL, observed.ConsoleWindow);
			Assert.Equal(consoleKind == "desktop", launch.ConsoleWindow == 0);
			Assert.NotEqual(launch.ConsoleWindow, observed.ConsoleWindow);

			if (terminateParent)
			{
				launch.Parent.Kill();
				await ConsoleSession.WaitForExitAsync(launch.Parent);
				Assert.False(launch.Helper.HasExited, "The helper must outlive abrupt parent termination.");
				await session.ControlAsync(launch.Helper, "interrupt");
			}
			else
			{
				await session.DetachParentAsync(launch);
			}
			await session.FinishAsync(launch.Helper, "native", terminateParent ? 130 : 7);
		}

		[Fact]
		public async Task UnrelatedNativeCliUsesTheSameTerminalContractAsync()
		{
			RequireIntegrationEnvironment();
			await using ConsoleSession session = new ConsoleSession(_output, "second-cli");
			ParentLaunch launch = await session.StartAsync("desktop", Path.Combine(Environment.SystemDirectory, "where.exe"), session.Directory, new[] { "/?" });
			await session.DetachParentAsync(launch);
			await session.FinishAsync(launch.Helper, "where", 0);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task DisappearingLaunchInputsDoNotRetryTheChildElsewhereAsync(bool removeDirectory)
		{
			RequireIntegrationEnvironment();
			await using ConsoleSession session = new ConsoleSession(_output, "removed-input");
			string executable = session.Recorder;
			string directory = session.Directory;
			string recordFile = Path.Combine(session.Directory, "must-not-run.bin");
			if (removeDirectory)
			{
				directory = Path.Combine(session.Directory, "removed-directory");
				System.IO.Directory.CreateDirectory(directory);
			}
			else
			{
				executable = Path.Combine(session.Directory, "removed-native.exe");
				File.Copy(session.Recorder, executable);
			}
			Assert.True(File.Exists(executable));
			Assert.True(System.IO.Directory.Exists(directory));
			IReadOnlyList<string> handoff = new TerminalLaunchCommand(executable, directory, new[] { "--record", recordFile }).ToHelperArguments();
			if (removeDirectory)
			{
				System.IO.Directory.Delete(directory);
			}
			else
			{
				File.Delete(executable);
			}
			ParentLaunch launch = await session.StartHandoffAsync("desktop", handoff);
			await session.DetachParentAsync(launch);
			await session.FinishAsync(launch.Helper, "failed-start", 1, removeDirectory
				? "The requested working directory is no longer available"
				: "Command could not start");
			Assert.False(File.Exists(recordFile), "A failed launch must not retry the command from a fallback directory.");
		}

		[Fact]
		public async Task SimultaneousCommandsKeepArgumentsDirectoriesAndInterruptsIsolatedAsync()
		{
			RequireIntegrationEnvironment();
			await using ConsoleSession session = new ConsoleSession(_output, "parallel");
			List<(ParentLaunch Launch, string[] Arguments, string Directory, string Record)> launches = new List<(ParentLaunch, string[], string, string)>();
			foreach (string name in new[] { "first", "second" })
			{
				string directory = Path.Combine(session.Directory, name);
				System.IO.Directory.CreateDirectory(directory);
				string record = Path.Combine(session.Directory, name + ".bin");
				string[] arguments = { "--record", record, name, "--interrupt" };
				ParentLaunch launch = await session.StartAsync("desktop", session.Recorder, directory, arguments);
				launches.Add((launch, arguments, directory, record));
				await session.DetachParentAsync(launch);
			}
			List<ulong> consoles = new List<ulong>();
			foreach ((ParentLaunch _, string[] arguments, string directory, string record) in launches)
			{
				NativeObservation observed = await session.ReadObservationAsync(record);
				Assert.Equal(arguments, observed.Arguments);
				Assert.Equal(directory, observed.WorkingDirectory);
				Assert.NotEqual(0UL, observed.ConsoleWindow);
				consoles.Add(observed.ConsoleWindow);
			}
			Assert.NotEqual(consoles[0], consoles[1]);
			await session.ControlAsync(launches[0].Launch.Helper, "interrupt");
			await session.FinishAsync(launches[0].Launch.Helper, "first", 130);
			string secondConsole = await session.CaptureAsync(launches[1].Launch.Helper);
			Assert.DoesNotContain("Command exited with code", secondConsole);
			await session.ControlAsync(launches[1].Launch.Helper, "interrupt");
			await session.FinishAsync(launches[1].Launch.Helper, "second", 130);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task AbandonedParentControlPipeCleansUpItsUnclaimedHelperAsync(bool helperExitsFirst)
		{
			RequireIntegrationEnvironment();
			await using ConsoleSession session = new ConsoleSession(_output, "abandoned-parent");
			string record = Path.Combine(session.Directory, "waiting-child.bin");
			ParentLaunch launch = await session.StartAsync("desktop", session.Recorder, session.Directory, new[] { "--record", record, "--interrupt" });
			await session.ReadObservationAsync(record);
			if (helperExitsFirst)
			{
				await session.ControlAsync(launch.Helper, "interrupt");
				await session.FinishAsync(launch.Helper, "already-exited", 130);
			}
			// An aborted test must not leave a helper alive before the explicit ownership handoff.
			launch.Parent.StandardInput.Close();
			await ConsoleSession.WaitForExitAsync(launch.Parent);
			await ConsoleSession.WaitForExitAsync(launch.Helper);
			Assert.Equal(1, launch.Parent.ExitCode);
		}

		[Fact]
		public async Task FailedCaptureReportsAnErrorInsteadOfMissingEvidenceAsSuccessAsync()
		{
			RequireIntegrationEnvironment();
			await using ConsoleSession session = new ConsoleSession(_output, "capture-failure");
			string record = Path.Combine(session.Directory, "waiting-child.bin");
			ParentLaunch launch = await session.StartAsync("desktop", session.Recorder, session.Directory, new[] { "--record", record, "--interrupt" });
			await session.ReadObservationAsync(record);
			string capture = Path.Combine(session.Directory, "missing-directory", "console.txt");
			await session.ControlAsync(launch.Helper, 16, "capture", capture);
			Assert.False(File.Exists(capture));
			await session.DetachParentAsync(launch);
			await session.ControlAsync(launch.Helper, "interrupt");
			await session.FinishAsync(launch.Helper, "capture-failure", 130);
		}

		[Fact]
		public async Task MalformedHelperArgumentsFailVisiblyAndRetainAPromptAsync()
		{
			RequireIntegrationEnvironment();
			await using ConsoleSession session = new ConsoleSession(_output, "malformed");
			ParentLaunch launch = await session.StartHandoffAsync("desktop", new[] { "terminal-run", "--bad-option" });
			await session.DetachParentAsync(launch);
			await session.FinishAsync(launch.Helper, "malformed", 1, "Expected --executable");
		}

		sealed record ParentLaunch(Process Parent, Process Helper, ulong ConsoleWindow);
		sealed record NativeObservation(string[] Arguments, string WorkingDirectory, ulong ConsoleWindow);

		/// <summary>Owns only this test's subprocesses and evidence. Never invokes a console API in the test host.</summary>
		sealed class ConsoleSession : IAsyncDisposable
		{
			static readonly TimeSpan s_timeout = TimeSpan.FromSeconds(30);
			readonly ITestOutputHelper _output;
			readonly string _helper;
			readonly string _parent;
			readonly bool _isolateRuntime;
			readonly List<Process> _owned = new List<Process>();
			readonly Dictionary<Process, Task<string>> _errors = new Dictionary<Process, Task<string>>();

			public string Directory { get; }
			public string Recorder { get; }

			public ConsoleSession(ITestOutputHelper output, string scenario)
			{
				_output = output;
				_helper = RequireExecutable(Environment.GetEnvironmentVariable("UNREAL_TOOLBOX_TERMINAL_HELPER"), "UNREAL_TOOLBOX_TERMINAL_HELPER");
				Recorder = RequireExecutable(Environment.GetEnvironmentVariable("UNREAL_TOOLBOX_TERMINAL_RECORDER"), "UNREAL_TOOLBOX_TERMINAL_RECORDER");
				_parent = RequireExecutable(Path.Combine(AppContext.BaseDirectory, "TerminalFixtures", "Parent", "UnrealToolbox.TerminalTestParent.exe"), "Build the test project's isolated parent fixture");
				_isolateRuntime = Environment.GetEnvironmentVariable("UNREAL_TOOLBOX_TERMINAL_ISOLATE_RUNTIME") == "1";
				if (_isolateRuntime)
				{
					string helperDirectory = Path.GetDirectoryName(_helper)!;
					using JsonDocument config = JsonDocument.Parse(File.ReadAllText(Path.ChangeExtension(_helper, ".runtimeconfig.json")));
					JsonElement options = config.RootElement.GetProperty("runtimeOptions");
					Assert.True(options.TryGetProperty("includedFrameworks", out JsonElement frameworks) && frameworks.GetArrayLength() > 0, "Runtime isolation requires a self-contained helper publish.");
					Assert.False(options.TryGetProperty("framework", out _));
					Assert.False(options.TryGetProperty("frameworks", out _));
					foreach (string file in new[] { "coreclr.dll", "hostfxr.dll", "hostpolicy.dll", "System.Private.CoreLib.dll" })
					{
						Assert.True(File.Exists(Path.Combine(helperDirectory, file)), "Missing self-contained runtime file: " + file);
					}
				}
				string evidenceRoot = Environment.GetEnvironmentVariable("UNREAL_TOOLBOX_TERMINAL_EVIDENCE") ?? Path.Combine(Path.GetTempPath(), "ToolboxTerminalIntegration");
				Assert.True(Path.IsPathFullyQualified(evidenceRoot), "The evidence directory must be absolute.");
				Directory = Path.Combine(evidenceRoot, scenario + " space 雪 " + Guid.NewGuid().ToString("N"));
				System.IO.Directory.CreateDirectory(Directory);
				_output.WriteLine("Native console evidence: " + Directory);
			}

			static string RequireExecutable(string? path, string setting)
			{
				Assert.True(!String.IsNullOrEmpty(path) && Path.IsPathFullyQualified(path) && File.Exists(path), "Missing executable prerequisite: " + setting);
				return path!;
			}

			public Task<ParentLaunch> StartAsync(string consoleKind, string executable, string directory, IReadOnlyList<string> arguments)
				=> StartHandoffAsync(consoleKind, new TerminalLaunchCommand(executable, directory, arguments).ToHelperArguments());

			public async Task<ParentLaunch> StartHandoffAsync(string consoleKind, IReadOnlyList<string> arguments)
			{
				ProcessStartInfo startInfo = StartInfo(_parent, new[] { consoleKind, _helper, Directory, _isolateRuntime ? "1" : "0", "--" }.Concat(arguments));
				startInfo.RedirectStandardInput = true;
				startInfo.RedirectStandardOutput = true;
				startInfo.RedirectStandardError = true;
				Process parent = Process.Start(startInfo) ?? throw new InvalidOperationException("The isolated test parent did not start.");
				_owned.Add(parent);
				_errors.Add(parent, parent.StandardError.ReadToEndAsync());
				string? report = await parent.StandardOutput.ReadLineAsync().WaitAsync(s_timeout, TestContext.Current.CancellationToken);
				Assert.NotNull(report);
				using JsonDocument document = JsonDocument.Parse(report);
				int helperId = document.RootElement.GetProperty("ProcessId").GetInt32();
				Assert.True(helperId > 0);
				Process helper = Process.GetProcessById(helperId);
				_owned.Add(helper);
				_ = helper.Handle; // Retain the handle before allowing its parent to exit.
				ulong console = unchecked((ulong)document.RootElement.GetProperty("ConsoleWindow").GetInt64());
				_output.WriteLine($"Owned parent {parent.Id}, helper {helper.Id}, parent console {console}.");
				return new ParentLaunch(parent, helper, console);
			}

			public async Task DetachParentAsync(ParentLaunch launch)
			{
				await launch.Parent.StandardInput.WriteLineAsync("detach");
				await launch.Parent.StandardInput.FlushAsync();
				await WaitForExitAsync(launch.Parent);
				Assert.Equal(0, launch.Parent.ExitCode);
				Assert.False(launch.Helper.HasExited, "A retained terminal must survive normal parent exit.");
			}

			static ProcessStartInfo StartInfo(string executable, IEnumerable<string> arguments)
			{
				ProcessStartInfo startInfo = new ProcessStartInfo(executable)
				{
					UseShellExecute = false,
					CreateNoWindow = true,
					WindowStyle = ProcessWindowStyle.Hidden
				};
				foreach (string argument in arguments)
				{
					startInfo.ArgumentList.Add(argument);
				}
				return startInfo;
			}

			public static Task WaitForExitAsync(Process process)
				=> process.WaitForExitAsync(TestContext.Current.CancellationToken).WaitAsync(s_timeout, TestContext.Current.CancellationToken);

			public Task ControlAsync(Process helper, params string[] action)
				=> ControlAsync(helper, 0, action);

			public async Task ControlAsync(Process helper, int expectedExitCode, params string[] action)
			{
				Assert.Equal(expectedExitCode, await RunControllerAsync(helper, action));
			}

			async Task<int> RunControllerAsync(Process helper, params string[] action)
			{
				Assert.False(helper.HasExited, "The terminal helper exited before console control completed.");
				using Process controller = Process.Start(StartInfo(Recorder, new[] { "--control", helper.Id.ToString(System.Globalization.CultureInfo.InvariantCulture) }.Concat(action)))
					?? throw new InvalidOperationException("The native console controller did not start.");
				try
				{
					await WaitForExitAsync(controller);
					return controller.ExitCode;
				}
				finally
				{
					if (!controller.HasExited)
					{
						controller.Kill(entireProcessTree: true);
						await controller.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(10));
					}
				}
			}

			public async Task<string> CaptureAsync(Process helper, bool allowPendingConsole = false)
			{
				string capture = Path.Combine(Directory, $"console-{helper.Id}.txt");
				int exitCode = await RunControllerAsync(helper, "capture", capture);
				if (allowPendingConsole && exitCode == 10)
				{
					// FreeConsole/AllocConsole can briefly leave a live helper unattached during startup.
					Assert.False(helper.HasExited, "The terminal helper exited before its console became available.");
					return String.Empty;
				}
				Assert.Equal(0, exitCode);
				return await File.ReadAllTextAsync(capture, Encoding.Unicode, TestContext.Current.CancellationToken);
			}

			static async Task EventuallyAsync(Func<Task<bool>> predicate, string message)
			{
				Stopwatch stopwatch = Stopwatch.StartNew();
				while (stopwatch.Elapsed < s_timeout)
				{
					if (await predicate())
					{
						return;
					}
					await Task.Delay(100, TestContext.Current.CancellationToken);
				}
				Assert.Fail(message);
			}

			public async Task<NativeObservation> ReadObservationAsync(string file)
			{
				await EventuallyAsync(() => Task.FromResult(File.Exists(file) && new FileInfo(file).Length > 0), "The native child did not record argv/cwd.");
				using BinaryReader reader = new BinaryReader(File.OpenRead(file));
				uint count = reader.ReadUInt32();
				Assert.InRange(count, 0U, 1024U);
				string[] arguments = new string[count];
				for (int index = 0; index < arguments.Length; index++)
				{
					arguments[index] = ReadNativeString(reader);
				}
				return new NativeObservation(arguments, ReadNativeString(reader), reader.ReadUInt64());
			}

			static string ReadNativeString(BinaryReader reader)
			{
				uint length = reader.ReadUInt32();
				Assert.InRange(length, 0U, 32768U);
				byte[] data = reader.ReadBytes(checked((int)length * 2));
				Assert.Equal((int)length * 2, data.Length);
				return Encoding.Unicode.GetString(data);
			}

			public async Task FinishAsync(Process helper, string name, int expectedExitCode, string? expectedText = null)
			{
				string text = String.Empty;
				await EventuallyAsync(async () =>
				{
					text = await CaptureAsync(helper, allowPendingConsole: true);
					return text.Contains("PS ", StringComparison.Ordinal);
				}, "The helper did not retain a PowerShell prompt.");
				Assert.Contains(expectedText ?? $"Command exited with code {expectedExitCode}.", text);
				string marker = Path.Combine(Directory, name + ".prompt-ready");
				// Deliberate test input to the retained prompt, never production argv transport.
				string command = "[IO.File]::WriteAllText('" + marker.Replace("'", "''", StringComparison.Ordinal) + "','ready')\r";
				await ControlAsync(helper, "input", command);
				await EventuallyAsync(() => Task.FromResult(File.Exists(marker)), "The prompt did not execute console input.");
				Assert.Equal("ready", await File.ReadAllTextAsync(marker, TestContext.Current.CancellationToken));
				await ControlAsync(helper, "input", "exit\r");
				await WaitForExitAsync(helper);
				Assert.Equal(expectedExitCode, helper.ExitCode);
			}

			public async ValueTask DisposeAsync()
			{
				List<Exception> failures = new List<Exception>();
				foreach (Process process in Enumerable.Reverse(_owned))
				{
					try
					{
						if (!process.HasExited)
						{
							process.Kill(entireProcessTree: true);
						}
						await process.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(10));
						if (_errors.TryGetValue(process, out Task<string>? errors))
						{
							string text = await errors.WaitAsync(TimeSpan.FromSeconds(10));
							if (!String.IsNullOrWhiteSpace(text))
							{
								_output.WriteLine(text);
							}
						}
					}
					catch (Exception exception)
					{
						_output.WriteLine("Owned process cleanup failed: " + exception);
						failures.Add(exception);
					}
					finally
					{
						process.Dispose();
					}
				}
				if (failures.Count > 0)
				{
					throw new AggregateException("Terminal integration process cleanup failed.", failures);
				}
			}
		}
	}
}
