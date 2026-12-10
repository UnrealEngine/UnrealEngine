// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

extern alias ToolboxCli;

using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Threading.Tasks;
using Xunit;
using CliTerminalCommand = ToolboxCli::UnrealToolbox.TerminalLaunchCommand;
using Runner = ToolboxCli::UnrealToolbox.Cli.TerminalRunner;

namespace UnrealToolbox.Tests
{
	[Collection("Terminal console integration")]
	public class TerminalRunTests
	{
		const string PromptExecutableVariable = "UNREAL_TOOLBOX_TERMINAL_EXECUTABLE";

		[Theory]
		[InlineData("node.exe", true)]
		[InlineData("node20", true)]
		[InlineData("node-lts", true)]
		[InlineData("org.nodejs.node", true)]
		[InlineData("Cmd.Exe.MUI", false)]
		[InlineData("FINDSTR.EXE.MUI", false)]
		[InlineData("com.apple.cat", false)]
		[InlineData("com.apple.zsh", false)]
		[InlineData("acme.exe", null)]
		[InlineData("com.acme.custom-runtime", null)]
		public void RuntimeMetadataKeepsUnrecognizedVendorImagesUncertain(string identity, bool? expected)
		{
			Assert.Equal(expected, CliTerminalCommand.ClassifyRuntimeImageName(identity));
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public void ConfirmedNonNodeImagesRetainTheirNativeArgumentsAndCloseOwnership(bool namedNode)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses native Windows image metadata.");
			DirectoryInfo directory = Directory.CreateTempSubdirectory("toolbox-non-node-");
			try
			{
				string runtime = Path.Combine(directory.FullName, namedNode ? "node.exe" : "reader.exe");
				File.Copy(Path.Combine(Environment.SystemDirectory, "cmd.exe"), runtime);
				File.WriteAllText(Path.Combine(directory.FullName, "selected.js"), String.Empty);
				File.WriteAllText(Path.Combine(directory.FullName, "foreign.js"), String.Empty);
				CliTerminalCommand selected = new CliTerminalCommand(runtime, directory.FullName, new[] { "./selected.js" });
				CliTerminalCommand retained = selected with { Arguments = new[] { "./foreign.js" } };
				Assert.False(CliTerminalCommand.ReadNodeRuntimeImage(runtime));
				Assert.False(selected.RequiresNodeEntrypoint);
				Assert.Equal(selected.Arguments, Runner.CreateChildStartInfo(selected).ArgumentList);
				Assert.True(Runner.IsSelectedEntrypoint(selected, retained));
			}
			finally
			{
				directory.Delete(recursive: true);
			}
		}

		[Fact]
		public void OpaqueRuntimeOwnershipChecksKeepNativeArgumentsLiteral()
		{
			DirectoryInfo directory = Directory.CreateTempSubdirectory("toolbox-opaque-argv-");
			try
			{
				string runtime = Path.Combine(directory.FullName, OperatingSystem.IsMacOS() ? "custom-runtime" : "custom-runtime.exe");
				File.WriteAllBytes(runtime, Array.Empty<byte>());
				File.WriteAllText(Path.Combine(directory.FullName, "selected.js"), String.Empty);
				File.WriteAllText(Path.Combine(directory.FullName, "foreign.js"), String.Empty);
				CliTerminalCommand selected = new CliTerminalCommand(runtime, directory.FullName, new[] { "./selected.js" });
				CliTerminalCommand parsed = CliTerminalCommand.Parse(selected.ToHelperArguments().Skip(1).ToArray());
				Assert.Null(CliTerminalCommand.ReadNodeRuntimeImage(runtime));
				Assert.True(parsed.RequiresNodeEntrypoint);
				Assert.False(Runner.IsSelectedEntrypoint(parsed, parsed with { Arguments = new[] { "./foreign.js" } }));
				Assert.Equal(selected.Arguments, Runner.CreateChildStartInfo(parsed).ArgumentList);
			}
			finally
			{
				directory.Delete(recursive: true);
			}
		}

		[Theory]
		[InlineData("ctrl-d", "\u0004")]
		[InlineData("escape-then-ctrl-d", "\u001b\u0004")]
		[InlineData("ctrl-c", "\u0003")]
		public void MacCloseSendsOneShortcutWithoutAnEofForTheResumedShell(string key, string expected)
		{
			Assert.Equal(expected, Runner.GetMacCloseKeys(key));
		}

		[Fact]
		public async Task SharedConsoleOwnershipWaitHasABoundAsync()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows console ownership.");
			Assert.False(await Runner.WaitForConsoleOwnershipAsync(Array.Empty<Process>()).WaitAsync(TimeSpan.FromSeconds(5)));
		}

		[Theory]
		[InlineData("UnrealToolbox.MacProcessInfo", 136, new[] { 12, 16, 100, 108, 120, 128 })]
		[InlineData("UnrealToolbox.FileIdentity+MacFileStatus", 144, new[] { 0, 8 })]
		public void DarwinNativeLayoutsRetainTheVerifiedKernelOffsets(string name, int size, int[] offsets)
		{
			Type native = typeof(Runner).Assembly.GetType(name, throwOnError: true)!;
			Assert.Equal(size, Marshal.SizeOf(native));
			int[] actualOffsets = native.GetFields(BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic)
				.Select(field => field.GetCustomAttribute<FieldOffsetAttribute>()!.Value).Order().ToArray();
			Assert.Equal(offsets, actualOffsets);
		}

		[Theory]
		[InlineData("valid", true)]
		[InlineData("reused-parent", false)]
		[InlineData("older-than-command", false)]
		[InlineData("unreadable", null)]
		[InlineData("missing-parent", null)]
		[InlineData("cycle", false)]
		public void CommandDescendantsRequireChronologicalParentLinks(string scenario, bool? expected)
		{
			using Process command = Process.GetCurrentProcess();
			DateTime startedUtc = command.StartTime.ToUniversalTime();
			int descendantId = command.Id + 1;
			int parentId = command.Id + 2;
			Dictionary<int, (DateTime StartedUtc, int ParentId)> processes = new Dictionary<int, (DateTime, int)>
			{
				{ descendantId, (startedUtc.AddSeconds(2), parentId) },
				{ parentId, (startedUtc.AddSeconds(1), command.Id) },
			};
			if (scenario == "reused-parent")
			{
				processes[parentId] = (startedUtc.AddSeconds(3), command.Id);
			}
			else if (scenario == "older-than-command")
			{
				processes[parentId] = (startedUtc.AddSeconds(-1), command.Id);
			}
			else if (scenario == "missing-parent")
			{
				processes[parentId] = (startedUtc.AddSeconds(1), 0);
			}
			else if (scenario == "cycle")
			{
				processes[parentId] = (startedUtc.AddSeconds(2), descendantId);
			}
			Assert.Equal(expected, Runner.IsCommandDescendant(descendantId, command, id =>
				scenario == "unreadable" && id == parentId ? throw new Win32Exception(5) : processes[id]));
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task PromptOwnerMustExistBeforeTheForegroundProcessAsync(bool reusedOwner)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows process ancestry.");
			using Process current = Process.GetCurrentProcess();
			ProcessStartInfo start = new ProcessStartInfo(Path.Combine(Environment.SystemDirectory, "WindowsPowerShell", "v1.0", "powershell.exe"))
			{
				UseShellExecute = false,
				CreateNoWindow = true,
			};
			start.ArgumentList.Add("-NoProfile");
			start.ArgumentList.Add("-NonInteractive");
			start.ArgumentList.Add("-Command");
			start.ArgumentList.Add("Start-Sleep -Seconds 30");
			using Process first = Process.Start(start) ?? throw new InvalidOperationException("Unable to start the foreground fixture.");
			Process? host = null;
			try
			{
				host = Process.Start(start) ?? throw new InvalidOperationException("Unable to start the command fixture.");
				Process foreground = reusedOwner ? current : first;
				Process owner = reusedOwner ? first : current;
				string token = $"{owner.Id}:{owner.StartTime.ToUniversalTime().Ticks}";
				(Process? observedForeground, Process? observedOwner) = Runner.OpenForegroundOwners(host, foreground.Id, token,
					process => Process.GetProcessById(process.Id == host.Id ? foreground.Id : owner.Id));
				using (observedForeground)
				using (observedOwner)
				{
					Assert.Equal(reusedOwner ? null : foreground.Id, observedForeground?.Id);
					Assert.Equal(reusedOwner ? null : owner.Id, observedOwner?.Id);
				}
			}
			finally
			{
				foreach (Process fixture in host == null ? new[] { first } : new[] { first, host })
				{
					if (!fixture.HasExited)
					{
						fixture.Kill(entireProcessTree: true);
					}
					await fixture.WaitForExitAsync();
				}
				host?.Dispose();
			}
		}

		[Fact]
		public void ChildAndRetainedPowerShellDoNotInheritADumbTerminal()
		{
			string? original = Environment.GetEnvironmentVariable("TERM");
			try
			{
				Environment.SetEnvironmentVariable("TERM", "dumb");
				Assert.False(Runner.CreateChildStartInfo(Create()).Environment.ContainsKey("TERM"));
				Assert.False(Runner.CreatePromptStartInfo(Path.GetTempPath(), null).Environment.ContainsKey("TERM"));
				Assert.Equal("dumb", Environment.GetEnvironmentVariable("TERM"));
			}
			finally
			{
				Environment.SetEnvironmentVariable("TERM", original);
			}
		}

		[Theory]
		[InlineData("dumb", null)]
		[InlineData("DUMB", null)]
		[InlineData("xterm-256color", "xterm-256color")]
		public void InteractiveEnvironmentRepairsDumbAndPreservesUsableTerminalValues(string terminal, string? expected)
		{
			string? parent = Environment.GetEnvironmentVariable("TERM");
			ProcessStartInfo start = Runner.CreateChildStartInfo(Create());
			start.Environment["TERM"] = terminal;
			Runner.PrepareInteractiveEnvironment(start);
			Assert.Equal(expected, start.Environment.TryGetValue("TERM", out string? actual) ? actual : null);
			Assert.Equal(parent, Environment.GetEnvironmentVariable("TERM"));
		}

		[Theory]
		[InlineData("Codex CLI", "ctrl-d")]
		[InlineData("Codex CLI", "escape-then-ctrl-d")]
		[InlineData("--", "ctrl-d")]
		[InlineData("Copilot CLI", "ctrl-d-then-ctrl-c")]
		public void TerminalPresentationAndCloseKeyPreserveTheChildArgumentBoundary(string title, string closeKey)
		{
			CliTerminalCommand command = Create(new[] { "--title", "child option", "--close-key", "literal" }) with
			{
				Title = title, CloseKey = closeKey,
			};
			CliTerminalCommand parsed = CliTerminalCommand.Parse(command.ToHelperArguments().Skip(1).ToArray());
			Assert.Equal(command.Title, parsed.Title);
			Assert.Equal(command.CloseKey, parsed.CloseKey);
			Assert.Equal(command.Arguments, parsed.Arguments);
		}

		[Theory]
		[InlineData("bad\nname", "ctrl-c")]
		[InlineData("Name", "shutdown; exit")]
		public void TerminalPresentationAndCloseOptionsRejectInvalidInput(string title, string closeKey)
		{
			Assert.Throws<ArgumentException>(() => (Create() with { Title = title, CloseKey = closeKey }).ToHelperArguments());
		}

		[Fact]
		public void NativeNpmCodexKeepsItsSelectedPackageOwnership()
		{
			string package = Path.Combine(Path.GetTempPath(), "selected npm", "codex");
			ProcessStartInfo start = Runner.CreateChildStartInfo(Create() with { CodexNpmPackageRoot = package });
			Assert.Equal(package, start.Environment["CODEX_MANAGED_PACKAGE_ROOT"]);
			Assert.Equal("1", start.Environment["CODEX_MANAGED_BY_NPM"]);
			Assert.False(start.Environment.ContainsKey("CODEX_MANAGED_BY_BUN"));
			Assert.False(start.Environment.ContainsKey("CODEX_MANAGED_BY_PNPM"));
			Assert.False(start.Environment.ContainsKey("CODEX_MANAGED_BY_VITE_PLUS"));
		}

		[Fact]
		public void PromptCarriesOnlyExecutableDataWithoutChangingParentEnvironment()
		{
			string executable = Path.Combine(Path.GetTempPath(), "space '雪' $(not-code)", "horde.exe");
			string? originalPath = Environment.GetEnvironmentVariable("PATH");
			string? originalCarrier = Environment.GetEnvironmentVariable(PromptExecutableVariable);
			ProcessStartInfo prompt = Runner.CreatePromptStartInfo(Path.GetTempPath(), executable);
			ProcessStartInfo other = Runner.CreatePromptStartInfo(Path.GetTempPath(), Path.Combine(Path.GetTempPath(), "other.exe"));

			Assert.Equal(Path.Combine(Environment.SystemDirectory, "WindowsPowerShell", "v1.0", "powershell.exe"), prompt.FileName);
			Assert.Equal(Path.GetTempPath(), prompt.WorkingDirectory);
			Assert.False(prompt.UseShellExecute);
			Assert.False(prompt.RedirectStandardInput);
			Assert.False(prompt.RedirectStandardOutput);
			Assert.False(prompt.RedirectStandardError);
			Assert.Contains("-NoProfile", prompt.ArgumentList);
			Assert.Contains("-NoExit", prompt.ArgumentList);
			Assert.Equal(other.ArgumentList, prompt.ArgumentList);
			Assert.Equal(executable, prompt.Environment[PromptExecutableVariable]);
			Assert.Equal(originalPath, prompt.Environment["PATH"]);
			Assert.Equal(originalPath, Environment.GetEnvironmentVariable("PATH"));
			Assert.Equal(originalCarrier, Environment.GetEnvironmentVariable(PromptExecutableVariable));
			string bootstrap = Encoding.Unicode.GetString(Convert.FromBase64String(prompt.ArgumentList.Last()));
			Assert.DoesNotContain(executable, bootstrap);
		}

		[Fact]
		public void UnparsedRequestRetainsOrdinaryUnboundPrompt()
		{
			ProcessStartInfo prompt = Runner.CreatePromptStartInfo(Path.GetTempPath(), null);

			Assert.Equal(new[] { "-NoLogo", "-NoProfile" }, prompt.ArgumentList);
			Assert.False(prompt.Environment.ContainsKey(PromptExecutableVariable));
		}

		[Fact]
		public void RetainedPromptDoesNotKeepInitialCommandArgumentsInItsEnvironment()
		{
			const string privateArgument = "private argument used only by the initial command";
			CliTerminalCommand command = Create(new[] { "--token", privateArgument });
			ProcessStartInfo prompt = Runner.CreatePromptStartInfo(command.WorkingDirectory, command.Executable, command: command);
			Assert.DoesNotContain(privateArgument, prompt.Environment["UNREAL_TOOLBOX_TERMINAL_COMMAND"]);
		}

		[Theory]
		[InlineData("horde.exe", "Application", false)]
		[InlineData("horde.com", "Application", false)]
		[InlineData("Set-Alias.exe", "Cmdlet", false)]
		[InlineData("horde.exe", "Application", true)]
		public async Task RetainedPromptUsesSelectedExecutableInsteadOfConflictingPathAsync(string fileName, string expectedBeforeType, bool missingSelected)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses the fixed Windows PowerShell prompt.");
			DirectoryInfo directory = Directory.CreateTempSubdirectory("UnrealToolbox-Prompt-");
			try
			{
				string selectedDirectory = Directory.CreateDirectory(Path.Combine(directory.FullName, "selected '雪' [brackets] $(throw 'injected') ; &")).FullName;
				string shadowDirectory = Directory.CreateDirectory(Path.Combine(directory.FullName, "shadow")).FullName;
				string selected = Path.Combine(selectedDirectory, fileName);
				string shadow = Path.Combine(shadowDirectory, fileName);
				string marker = Path.Combine(directory.FullName, "toolbox-selected");
				File.WriteAllText(marker, "fixture");
				if (!missingSelected)
				{
					File.Copy(Path.Combine(Environment.SystemDirectory, "where.exe"), selected);
				}
				File.Copy(Path.Combine(Environment.SystemDirectory, "cmd.exe"), shadow);
				ProcessStartInfo prompt = Runner.CreatePromptStartInfo(directory.FullName, selected);
				prompt.Environment["PATH"] = shadowDirectory;
				prompt.Environment["PATHEXT"] = ".COM;.EXE";
				prompt.Environment["TOOLBOX_TEST_BARE"] = Path.GetFileNameWithoutExtension(fileName);
				prompt.Environment["TOOLBOX_TEST_FULL"] = fileName;

				JsonElement result = await RunPromptProbeAsync(prompt);

				Assert.Equal(expectedBeforeType, result.GetProperty("BeforeType").GetString());
				if (expectedBeforeType == "Application")
				{
					Assert.Equal(shadow, result.GetProperty("Before").GetString(), ignoreCase: true);
				}
				Assert.Equal(result.GetProperty("Bare").GetString(), result.GetProperty("Full").GetString());
				Assert.Equal(selected, result.GetProperty("Selected").GetString());
				if (missingSelected)
				{
					Assert.NotEmpty(Assert.IsType<string>(result.GetProperty("Failure").GetString()));
					Assert.Equal(String.Empty, result.GetProperty("Output").GetString());
				}
				else
				{
					Assert.Equal(marker, result.GetProperty("Output").GetString());
					Assert.Equal(String.Empty, result.GetProperty("Failure").GetString());
				}
				Assert.Equal(shadowDirectory, result.GetProperty("Path").GetString());
				Assert.Equal(directory.FullName, result.GetProperty("Directory").GetString());
				Assert.False(result.GetProperty("CarrierPresent").GetBoolean());
			}
			finally
			{
				directory.Delete(recursive: true);
			}
		}

		[Fact]
		public async Task RetainedPromptForwardsPipelineInputAndNativeSuccessAsync()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses the fixed Windows PowerShell prompt.");
			DirectoryInfo directory = Directory.CreateTempSubdirectory("UnrealToolbox-Pipeline-");
			try
			{
				string marker = Path.Combine(directory.FullName, "input.txt");
				File.WriteAllText(marker, "fixture");
				ProcessStartInfo prompt = Runner.CreatePromptStartInfo(directory.FullName, Path.Combine(Environment.SystemDirectory, "findstr.exe"));
				prompt.Environment["PATH"] = Environment.SystemDirectory;
				prompt.Environment["TOOLBOX_TEST_BARE"] = "findstr";
				prompt.Environment["TOOLBOX_TEST_INPUT"] = marker;
				prompt.RedirectStandardInput = true;
				JsonElement result = await RunPromptProbeAsync(prompt, """

					$output = ('fixture' | & $env:TOOLBOX_TEST_BARE fixture | Microsoft.PowerShell.Utility\Out-String).Trim()
					& $env:TOOLBOX_TEST_BARE absent $env:TOOLBOX_TEST_INPUT > $null 2> $null
					$failureSucceeded = $?
					$failureCode = $LASTEXITCODE
					& $env:TOOLBOX_TEST_BARE fixture $env:TOOLBOX_TEST_INPUT > $null 2> $null
					$successSucceeded = $?
					$successCode = $LASTEXITCODE
					$result = @{ Output = $output; FailureSucceeded = $failureSucceeded; FailureCode = $failureCode; SuccessSucceeded = $successSucceeded; SuccessCode = $successCode }
					$json = Microsoft.PowerShell.Utility\ConvertTo-Json -InputObject $result -Compress
					[Console]::WriteLine([Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($json)))
					""");
				Assert.Equal("fixture", result.GetProperty("Output").GetString());
				Assert.False(result.GetProperty("FailureSucceeded").GetBoolean());
				Assert.Equal(1, result.GetProperty("FailureCode").GetInt32());
				Assert.True(result.GetProperty("SuccessSucceeded").GetBoolean());
				Assert.Equal(0, result.GetProperty("SuccessCode").GetInt32());
			}
			finally
			{
				directory.Delete(recursive: true);
			}
		}

		static async Task<JsonElement> RunPromptProbeAsync(ProcessStartInfo prompt, string? probe = null)
		{
			string bootstrap = String.Empty;
			int encodedIndex = prompt.ArgumentList.IndexOf("-EncodedCommand");
			if (encodedIndex >= 0)
			{
				bootstrap = Encoding.Unicode.GetString(Convert.FromBase64String(prompt.ArgumentList[encodedIndex + 1]));
			}
			string before = "$ErrorActionPreference = 'Stop'\n$ProgressPreference = 'SilentlyContinue'\nMicrosoft.PowerShell.Core\\Import-Module Microsoft.PowerShell.Utility\n$beforeCommand = Microsoft.PowerShell.Core\\Get-Command $env:TOOLBOX_TEST_BARE\n";
			string after = probe ?? """

				$bare = (Microsoft.PowerShell.Core\Get-Command $env:TOOLBOX_TEST_BARE).Definition
				$full = (Microsoft.PowerShell.Core\Get-Command $env:TOOLBOX_TEST_FULL).Definition
				$output = ''
				$failure = ''
				try { $output = (& $env:TOOLBOX_TEST_BARE toolbox-selected 2>&1 | Microsoft.PowerShell.Utility\Out-String).Trim() }
				catch { $failure = $_.FullyQualifiedErrorId }
				$result = [ordered]@{
				    Before = $beforeCommand.Definition
				    BeforeType = $beforeCommand.CommandType.ToString()
				    Bare = $bare
				    Full = $full
				    Selected = (Microsoft.PowerShell.Utility\ConvertFrom-Json -InputObject $env:UNREAL_TOOLBOX_TERMINAL_COMMAND).Executable
				    Output = $output
				    Failure = $failure
				    Path = $env:PATH
				    Directory = (Get-Location).Path
				    CarrierPresent = $null -ne [Environment]::GetEnvironmentVariable('UNREAL_TOOLBOX_TERMINAL_EXECUTABLE')
				}
				$json = Microsoft.PowerShell.Utility\ConvertTo-Json -InputObject $result -Compress
				[Console]::WriteLine([Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($json)))
				""";
			prompt.ArgumentList.Clear();
			prompt.ArgumentList.Add("-NoLogo");
			prompt.ArgumentList.Add("-NoProfile");
			prompt.ArgumentList.Add("-NonInteractive");
			prompt.ArgumentList.Add("-EncodedCommand");
			prompt.ArgumentList.Add(Convert.ToBase64String(Encoding.Unicode.GetBytes(before + bootstrap + after)));
			prompt.CreateNoWindow = true;
			prompt.RedirectStandardOutput = true;
			prompt.RedirectStandardError = true;
			using Process process = Process.Start(prompt) ?? throw new InvalidOperationException("Unable to start the isolated prompt probe.");
			if (prompt.RedirectStandardInput)
			{
				process.StandardInput.Close();
			}
			Task<string> output = process.StandardOutput.ReadToEndAsync();
			Task<string> error = process.StandardError.ReadToEndAsync();
			try
			{
				await process.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(20));
				string stderr = await error;
				Assert.True(process.ExitCode == 0, stderr);
				Assert.Equal(String.Empty, stderr);
				string json = Encoding.Unicode.GetString(Convert.FromBase64String((await output).Trim()));
				return JsonSerializer.Deserialize<JsonElement>(json);
			}
			finally
			{
				if (!process.HasExited)
				{
					process.Kill(entireProcessTree: true);
					await process.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(10));
				}
			}
		}

		static CliTerminalCommand Create(params string[] arguments)
			=> new CliTerminalCommand(Path.Combine(Path.GetTempPath(), "native.exe"), Path.GetTempPath(), arguments);

		[Fact]
		public void BothArgumentBoundariesPreserveLiteralChildData()
		{
			string[] arguments = { "", " ", "a b", "a\"b", "trailing\\", "雪", "&|<>^%PATH%!x!", "--", "--help", "--executable", "$(ProjectFile)", "line\nbreak" };
			CliTerminalCommand input = Create(arguments);
			CliTerminalCommand parsed = CliTerminalCommand.Parse(input.ToHelperArguments().Skip(1).ToArray());
			Assert.Equal(arguments, parsed.Arguments);
			System.Diagnostics.ProcessStartInfo child = Runner.CreateChildStartInfo(parsed);
			Assert.Equal(arguments, child.ArgumentList);
			Assert.Equal(input.WorkingDirectory, child.WorkingDirectory);
			Assert.False(child.UseShellExecute);
			Assert.False(child.RedirectStandardInput);
			Assert.False(child.RedirectStandardOutput);
			Assert.False(child.RedirectStandardError);
		}

		[Fact]
		public void ZeroChildArgumentsAndReorderedHelperOptionsAreValid()
		{
			CliTerminalCommand input = Create();
			CliTerminalCommand parsed = CliTerminalCommand.Parse(new[] { "--working-directory", input.WorkingDirectory, "--executable", input.Executable, "--" });
			Assert.Empty(parsed.Arguments);
			Assert.Equal(input.Executable, parsed.Executable);
		}

		[Theory]
		[InlineData("tool.bat")]
		[InlineData("tool.cmd")]
		[InlineData("tool.ps1")]
		public void NativeBoundaryDoesNotPretendScriptArgumentsAreLiteral(string fileName)
		{
			CliTerminalCommand input = Create("literal ' argument", "$(literal)") with { Executable = Path.Combine(Path.GetTempPath(), fileName) };
			if (OperatingSystem.IsMacOS())
			{
				Assert.Equal(input.Arguments, Runner.CreateChildStartInfo(input).ArgumentList);
			}
			else
			{
				Assert.Throws<ArgumentException>(input.Validate);
			}
		}

		[Fact]
		public void BareExecutableAndAmbiguousDirectoryCannotBeResolvedByHelper()
		{
			Assert.Throws<ArgumentException>((Create() with { Executable = "native.exe" }).Validate);
			Assert.Throws<ArgumentException>((Create() with { WorkingDirectory = "relative" }).Validate);
		}

		[Fact]
		public void InvalidValuesFailBeforeProcessCreationWithoutEchoingChildData()
		{
			Assert.Throws<ArgumentException>(() => Create("secret\0value").ToHelperArguments());
			Assert.Throws<ArgumentException>(() => Create(null!).ToHelperArguments());
			Assert.Throws<ArgumentException>((Create() with { WorkingDirectory = Path.GetTempPath() + "\0" }).Validate);
			Assert.Throws<ArgumentException>((Create() with { Executable = Path.Combine(Path.GetTempPath(), "bad\0.exe") }).Validate);
		}

		[Fact]
		public void OversizedArgumentsAreNotTruncatedOrChangedToAnotherTransport()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Windows command-line limits.");
			CliTerminalCommand command = Create(new string('x', 40000)) with { Executable = Path.Combine(Environment.SystemDirectory, "where.exe") };
			Assert.Equal(40000, command.ToHelperArguments().Last().Length);
			Assert.Throws<System.ComponentModel.Win32Exception>(() => System.Diagnostics.Process.Start(Runner.CreateChildStartInfo(command)));
			Assert.Throws<ProcessStartException>(() => new ProcessRunner().Start(new DetachedLaunch(command.Executable, command.ToHelperArguments())));
		}
		[Fact]
		public void MalformedHelperPrefixCannotConsumeChildOptions()
		{
			CliTerminalCommand input = Create();
			Assert.Throws<ArgumentException>(() => CliTerminalCommand.Parse(Array.Empty<string>()));
			Assert.Throws<ArgumentException>(() => CliTerminalCommand.Parse(new[] { "--executable", input.Executable, "--executable", input.Executable, "--" }));
			Assert.Throws<ArgumentException>(() => CliTerminalCommand.Parse(new[] { "--executable", input.Executable, "--working-directory", input.WorkingDirectory, "--help" }));
		}
	}
}
