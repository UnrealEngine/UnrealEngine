// Copyright Epic Games, Inc. All Rights Reserved.

extern alias ToolboxCli;

using System;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.Json;
using System.Threading.Tasks;
using Xunit;
using CliTerminalCommand = ToolboxCli::UnrealToolbox.TerminalLaunchCommand;
using Runner = ToolboxCli::UnrealToolbox.Cli.TerminalRunner;

namespace UnrealToolbox.Tests
{
	public class TerminalRunTests
	{
		const string PromptExecutableVariable = "UNREAL_TOOLBOX_TERMINAL_EXECUTABLE";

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
				if (!missingSelected)
				{
					File.Copy(Path.Combine(Environment.SystemDirectory, "cmd.exe"), selected);
				}
				File.Copy(Path.Combine(Environment.SystemDirectory, "where.exe"), shadow);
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
				Assert.Equal(selected, result.GetProperty("Bare").GetString());
				Assert.Equal(selected, result.GetProperty("Full").GetString());
				if (missingSelected)
				{
					Assert.NotEmpty(Assert.IsType<string>(result.GetProperty("Failure").GetString()));
					Assert.Equal(String.Empty, result.GetProperty("Output").GetString());
				}
				else
				{
					Assert.Equal("toolbox-selected", result.GetProperty("Output").GetString());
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

		static async Task<JsonElement> RunPromptProbeAsync(ProcessStartInfo prompt)
		{
			string bootstrap = String.Empty;
			int encodedIndex = prompt.ArgumentList.IndexOf("-EncodedCommand");
			if (encodedIndex >= 0)
			{
				bootstrap = Encoding.Unicode.GetString(Convert.FromBase64String(prompt.ArgumentList[encodedIndex + 1]));
			}
			string before = "$ErrorActionPreference = 'Stop'\n$ProgressPreference = 'SilentlyContinue'\nMicrosoft.PowerShell.Core\\Import-Module Microsoft.PowerShell.Utility\n$beforeCommand = Microsoft.PowerShell.Core\\Get-Command $env:TOOLBOX_TEST_BARE\n";
			string after = """

				$bare = (Microsoft.PowerShell.Core\Get-Command $env:TOOLBOX_TEST_BARE).Definition
				$full = (Microsoft.PowerShell.Core\Get-Command $env:TOOLBOX_TEST_FULL).Definition
				$output = ''
				$failure = ''
				try { $output = (& $env:TOOLBOX_TEST_BARE /d /c echo toolbox-selected 2>&1 | Microsoft.PowerShell.Utility\Out-String).Trim() }
				catch { $failure = $_.FullyQualifiedErrorId }
				$result = [ordered]@{
				    Before = $beforeCommand.Definition
				    BeforeType = $beforeCommand.CommandType.ToString()
				    Bare = $bare
				    Full = $full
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
			CliTerminalCommand input = Create() with { Executable = Path.Combine(Path.GetTempPath(), fileName) };
			Assert.Throws<ArgumentException>(input.Validate);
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
