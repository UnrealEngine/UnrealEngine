// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using Avalonia.Headless.XUnit;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	[Collection(AvaloniaDispatcherCollection.Name)]
	public sealed class ToolExtensionHostDiscoveryTests : IDisposable
	{
		readonly string _tempDirectory;
		string UserProfileDirectory => Path.Combine(_tempDirectory, "User Profile");
		public static bool IsWindows => OperatingSystem.IsWindows();

		public ToolExtensionHostDiscoveryTests()
		{
			string tempDirectory = IsWindows ? Environment.GetEnvironmentVariable("TEMP") ?? Path.GetTempPath() : Path.GetTempPath();
			_tempDirectory = Path.Combine(tempDirectory, $"ToolExtensionHostDiscoveryTests-{Guid.NewGuid():N}");
			Directory.CreateDirectory(_tempDirectory);
		}

		public void Dispose()
		{
			Directory.Delete(_tempDirectory, true);
		}

		[Theory(Skip = "Uses Windows executable fixtures.", SkipUnless = nameof(IsWindows))]
		[InlineData("claude")]
		[InlineData("claude.exe")]
		public async Task NativeClaudeOutsidePathStartsWithItsArguments(string command)
		{
			CreateNativeHost(Path.Combine(UserProfileDirectory, ".local", "bin"));
			ToolExtensionProcessRunner runner = CreateRunner();

			ToolExtensionProcessResult result = await runner.RunAsync(command, new[] { "/d", "/c", "echo", "native-host" }, TestContext.Current.CancellationToken);

			Assert.True(result.Started);
			Assert.Equal(0, result.ExitCode);
			Assert.Equal("native-host\r\n", result.StandardOutput);
		}

		[Fact(Skip = "Uses Windows executable fixtures.", SkipUnless = nameof(IsWindows))]
		public async Task PathExecutableRetainsPriorityOverStandardNativeLocation()
		{
			string pathDirectory = Path.Combine(_tempDirectory, "PATH installation");
			CreateNativeHost(pathDirectory);
			string nativeDirectory = Path.Combine(UserProfileDirectory, ".local", "bin");
			Directory.CreateDirectory(nativeDirectory);
			File.WriteAllText(Path.Combine(nativeDirectory, "claude.exe"), "invalid executable");
			ToolExtensionProcessRunner runner = CreateRunner(processPath: pathDirectory);

			ToolExtensionProcessResult result = await runner.RunAsync("claude", new[] { "/d", "/c", "echo", "path-host" }, TestContext.Current.CancellationToken);

			Assert.True(result.Started);
			Assert.Equal("path-host\r\n", result.StandardOutput);
		}

		[Fact(Skip = "Uses Windows executable fixtures.", SkipUnless = nameof(IsWindows))]
		public async Task NpmShellShimDoesNotHideNativeClaudeOutsidePath()
		{
			CreateNativeHost(Path.Combine(UserProfileDirectory, ".local", "bin"));
			string npmDirectory = Path.Combine(_tempDirectory, "npm");
			Directory.CreateDirectory(npmDirectory);
			File.WriteAllText(Path.Combine(npmDirectory, "claude"), "#!/bin/sh\n");
			CreateBatchHost(npmDirectory, "exit /b 23\r\n");
			ToolExtensionProcessRunner runner = CreateRunner(processPath: npmDirectory);

			ToolExtensionProcessResult result = await runner.RunAsync("claude", new[] { "/d", "/c", "echo", "native-host" }, TestContext.Current.CancellationToken);

			Assert.True(result.Started);
			Assert.Equal(0, result.ExitCode);
			Assert.Equal("native-host\r\n", result.StandardOutput);
		}

		[Theory(Skip = "Uses Windows executable fixtures.", SkipUnless = nameof(IsWindows))]
		[InlineData("process")]
		[InlineData("user")]
		[InlineData("machine")]
		public async Task NpmPosixShimDoesNotStartAsNativeClaude(string pathSource)
		{
			string npmDirectory = Path.Combine(_tempDirectory, "npm shims");
			CreateBatchHost(npmDirectory, "exit /b 0\r\n");
			File.WriteAllText(Path.Combine(npmDirectory, "claude"), "#!/bin/sh\n");
			ToolExtensionProcessRunner runner = CreateRunner(
				processPath: pathSource == "process" ? npmDirectory : null,
				userPath: pathSource == "user" ? npmDirectory : null,
				machinePath: pathSource == "machine" ? npmDirectory : null);

			ToolExtensionProcessResult result = await runner.RunAsync("claude", Array.Empty<string>(), TestContext.Current.CancellationToken);

			Assert.False(result.Started);
			Assert.Equal(-1, result.ExitCode);
			Assert.Equal("Host command claude was not found.", result.StartErrorMessage);
			Assert.Empty(result.StandardOutput);
			Assert.Empty(result.StandardError);
		}

		[Theory(Skip = "Uses Windows executable fixtures.", SkipUnless = nameof(IsWindows))]
		[InlineData("codex", "process")]
		[InlineData("codex", "user")]
		[InlineData("codex", "machine")]
		[InlineData("copilot", "process")]
		[InlineData("copilot", "user")]
		[InlineData("copilot", "machine")]
		public async Task NpmShellScriptDoesNotStartAsNativeHost(string command, string pathSource)
		{
			string npmDirectory = Path.Combine(_tempDirectory, "npm shims");
			CreateBatchHost(npmDirectory, "exit /b 0\r\n", fileName: command);
			File.WriteAllText(Path.Combine(npmDirectory, command), "#!/bin/sh\n");
			ToolExtensionProcessRunner runner = CreateRunner(
				processPath: pathSource == "process" ? npmDirectory : null,
				userPath: pathSource == "user" ? npmDirectory : null,
				machinePath: pathSource == "machine" ? npmDirectory : null);

			ToolExtensionProcessResult result = await runner.RunAsync(command, Array.Empty<string>(), TestContext.Current.CancellationToken);

			Assert.False(result.Started);
			Assert.Equal(-1, result.ExitCode);
			Assert.Equal($"Host command {command} was not found.", result.StartErrorMessage);
			Assert.Empty(result.StandardOutput);
			Assert.Empty(result.StandardError);
		}

		[Theory(Skip = "Uses Windows executable fixtures.", SkipUnless = nameof(IsWindows))]
		[InlineData("codex")]
		[InlineData("copilot")]
		public async Task NpmShellScriptDoesNotHideLaterNativeHost(string command)
		{
			string npmDirectory = Path.Combine(_tempDirectory, "npm shims");
			Directory.CreateDirectory(npmDirectory);
			File.WriteAllText(Path.Combine(npmDirectory, command), "#!/bin/sh\n");
			string nativeDirectory = Path.Combine(_tempDirectory, "native host");
			Directory.CreateDirectory(nativeDirectory);
			File.Copy(Path.Combine(Environment.SystemDirectory, "cmd.exe"), Path.Combine(nativeDirectory, $"{command}.exe"));
			ToolExtensionProcessRunner runner = CreateRunner(processPath: String.Join(Path.PathSeparator, npmDirectory, nativeDirectory));

			ToolExtensionProcessResult result = await runner.RunAsync(command, new[] { "/d", "/c", "echo", "native-host" }, TestContext.Current.CancellationToken);

			Assert.True(result.Started);
			Assert.Equal(0, result.ExitCode);
			Assert.Equal("native-host\r\n", result.StandardOutput);
			Assert.Empty(result.StandardError);
		}

		[Theory(Skip = "Uses Windows executable fixtures.", SkipUnless = nameof(IsWindows))]
		[InlineData(false)]
		[InlineData(true)]
		public async Task NativeHostWithoutExtensionStillStarts(bool usePathLookup)
		{
			string nativeDirectory = Path.Combine(_tempDirectory, "native host");
			Directory.CreateDirectory(nativeDirectory);
			string nativePath = Path.Combine(nativeDirectory, "native-fixture");
			File.Copy(Path.Combine(Environment.SystemDirectory, "cmd.exe"), nativePath);
			ToolExtensionProcessRunner runner = CreateRunner(processPath: nativeDirectory);

			ToolExtensionProcessResult result = await runner.RunAsync(usePathLookup ? "native-fixture" : nativePath,
				new[] { "/d", "/c", "echo", "extensionless-native-host" }, TestContext.Current.CancellationToken);

			Assert.True(result.Started);
			Assert.Equal(0, result.ExitCode);
			Assert.Equal("extensionless-native-host\r\n", result.StandardOutput);
			Assert.Empty(result.StandardError);
		}

		[Theory(Skip = "Uses Windows command-shell fixtures.", SkipUnless = nameof(IsWindows))]
		[InlineData("codex", ".cmd")]
		[InlineData("codex", ".bat")]
		[InlineData("copilot", ".cmd")]
		[InlineData("copilot", ".bat")]
		public async Task CommandShellSkipsNpmShellScript(string command, string extension)
		{
			string npmDirectory = Path.Combine(_tempDirectory, "npm (fixture) & 100% literal ! ^");
			CreateBatchHost(npmDirectory, "echo [%~1] [%~2]\r\nexit /b 17\r\n", extension, command);
			File.WriteAllText(Path.Combine(npmDirectory, command), "#!/bin/sh\n");
			ToolExtensionProcessRunner runner = CreateRunner(userPath: npmDirectory);

			ToolExtensionProcessResult result = await runner.RunAsync("cmd.exe", new[] { "/d", "/c", command, "plugin", "argument with spaces" }, TestContext.Current.CancellationToken);

			Assert.True(result.Started);
			Assert.Equal(17, result.ExitCode);
			Assert.Equal("[plugin] [argument with spaces]\r\n", result.StandardOutput);
			Assert.Empty(result.StandardError);
		}

		[Theory(Skip = "Uses Windows command-shell fixtures.", SkipUnless = nameof(IsWindows))]
		[InlineData("process")]
		[InlineData("user")]
		[InlineData("machine")]
		public async Task NpmBatchHostUsesResolvedPathAndPreservesArguments(string pathSource)
		{
			string npmDirectory = Path.Combine(_tempDirectory, "npm (fixture) & 100% literal ! ^");
			CreateBatchHost(npmDirectory, "echo [%~1] [%~2] [%~3]\r\nexit /b 17\r\n");
			ToolExtensionProcessRunner runner = CreateRunner(
				processPath: pathSource == "process" ? npmDirectory : null,
				userPath: pathSource == "user" ? npmDirectory : null,
				machinePath: pathSource == "machine" ? npmDirectory : null);

			ToolExtensionProcessResult result = await runner.RunAsync("cmd.exe", new[] { "/d", "/c", "claude.cmd", "plugin", "argument with spaces", String.Empty }, TestContext.Current.CancellationToken);

			Assert.True(result.Started);
			Assert.Equal(17, result.ExitCode);
			Assert.Equal("[plugin] [argument with spaces] []\r\n", result.StandardOutput);
			Assert.Empty(result.StandardError);
		}

		[Theory(Skip = "Uses Windows executable fixtures.", SkipUnless = nameof(IsWindows))]
		[InlineData("user", "/c", false)]
		[InlineData("machine", "/r", false)]
		[InlineData("process", "/d/c", false)]
		[InlineData("user", "/r", true)]
		public async Task CommandShellUsesResolvedNativeHost(string pathSource, string selector, bool attachedCommand)
		{
			string command = $"native-fixture-{Guid.NewGuid():N}";
			string hostDirectory = Path.Combine(_tempDirectory, "native (fixture) & %SystemRoot% ! ^");
			Directory.CreateDirectory(hostDirectory);
			File.Copy(Path.Combine(Environment.SystemDirectory, "findstr.exe"), Path.Combine(hostDirectory, $"{command}.exe"));
			string inputPath = Path.Combine(_tempDirectory, "native input.txt");
			File.WriteAllText(inputPath, "resolved-native-host\r\n", Encoding.ASCII);
			ToolExtensionProcessRunner runner = CreateRunner(
				processPath: pathSource == "process" ? hostDirectory : null,
				userPath: pathSource == "user" ? hostDirectory : null,
				machinePath: pathSource == "machine" ? hostDirectory : null);
			using CancellationTokenSource cancellationSource = CancellationTokenSource.CreateLinkedTokenSource(TestContext.Current.CancellationToken);
			cancellationSource.CancelAfter(TimeSpan.FromSeconds(5));
			string[] arguments = attachedCommand
				? new[] { "/d", $"{selector}{command}", "resolved-native-host", inputPath }
				: new[] { "/d", selector, command, "resolved-native-host", inputPath };

			ToolExtensionProcessResult result = await runner.RunAsync("cmd.exe", arguments, cancellationSource.Token);

			Assert.True(result.Started);
			Assert.Equal(0, result.ExitCode);
			Assert.Equal("resolved-native-host\r\n", result.StandardOutput);
			Assert.Empty(result.StandardError);
		}

		[Fact(Skip = "Uses Windows executable fixtures.", SkipUnless = nameof(IsWindows))]
		public async Task CommandShellUsesNativeClaudeOutsidePathBeforeNpmShim()
		{
			string nativeDirectory = Path.Combine(UserProfileDirectory, ".local", "bin");
			Directory.CreateDirectory(nativeDirectory);
			File.Copy(Path.Combine(Environment.SystemDirectory, "findstr.exe"), Path.Combine(nativeDirectory, "claude.exe"));
			string npmDirectory = Path.Combine(_tempDirectory, "npm");
			CreateBatchHost(npmDirectory, "echo npm-host\r\nexit /b 23\r\n");
			File.WriteAllText(Path.Combine(npmDirectory, "claude"), "#!/bin/sh\n");
			string inputPath = Path.Combine(_tempDirectory, "native input.txt");
			File.WriteAllText(inputPath, "native-host\r\n", Encoding.ASCII);
			ToolExtensionProcessRunner runner = CreateRunner(processPath: npmDirectory);
			using CancellationTokenSource cancellationSource = CancellationTokenSource.CreateLinkedTokenSource(TestContext.Current.CancellationToken);
			cancellationSource.CancelAfter(TimeSpan.FromSeconds(5));

			ToolExtensionProcessResult result = await runner.RunAsync("cmd.exe", new[] { "/d", "/c", "claude", "native-host", inputPath }, cancellationSource.Token);

			Assert.True(result.Started);
			Assert.Equal(0, result.ExitCode);
			Assert.Equal("native-host\r\n", result.StandardOutput);
			Assert.Empty(result.StandardError);
		}

		[Theory(Skip = "Uses Windows command-shell fixtures.", SkipUnless = nameof(IsWindows))]
		[InlineData("deployment", ".cmd")]
		[InlineData("working", ".cmd")]
		[InlineData("process", ".cmd")]
		[InlineData("process-user", ".cmd")]
		[InlineData("user-machine", ".cmd")]
		[InlineData("process", ".bat")]
		[InlineData("user-machine", ".bat")]
		[InlineData("same", ".bat")]
		public async Task ExtensionlessBatchResolutionPreservesDirectoryPriority(string location, string earlierExtension)
		{
			string command = $"batch-fixture-{Guid.NewGuid():N}";
			string earlierDirectory = location == "deployment" ? _tempDirectory : Path.Combine(_tempDirectory, "earlier host");
			string laterDirectory = location == "same" ? earlierDirectory : Path.Combine(_tempDirectory, "later host");
			CreateBatchHost(earlierDirectory, "echo earlier-host\r\nexit /b 17\r\n", earlierExtension, command);
			CreateBatchHost(laterDirectory, "echo later-host\r\nexit /b 23\r\n", earlierExtension == ".cmd" ? ".bat" : ".cmd", command);
			ToolExtensionProcessRunner runner = CreateRunner(
				processPath: location switch
				{
					"deployment" or "working" => laterDirectory,
					"process" => String.Join(Path.PathSeparator, earlierDirectory, laterDirectory),
					"same" => earlierDirectory,
					"process-user" => earlierDirectory,
					_ => null,
				},
				userPath: location == "process-user" ? laterDirectory : location == "user-machine" ? earlierDirectory : null,
				machinePath: location == "user-machine" ? laterDirectory : null,
				workingDirectory: location == "working" ? earlierDirectory : null);
			using CancellationTokenSource cancellationSource = CancellationTokenSource.CreateLinkedTokenSource(TestContext.Current.CancellationToken);
			cancellationSource.CancelAfter(TimeSpan.FromSeconds(5));

			ToolExtensionProcessResult result = await runner.RunAsync("cmd.exe", new[] { "/d", "/c", command }, cancellationSource.Token);

			Assert.True(result.Started);
			Assert.Equal(17, result.ExitCode);
			Assert.Equal("earlier-host\r\n", result.StandardOutput);
			Assert.Empty(result.StandardError);
		}

		[Fact(Skip = "Uses Windows executable fixtures.", SkipUnless = nameof(IsWindows))]
		public async Task CommandShellForwardsNativeTrailingBackslashesEmptyAndWhitespaceArguments()
		{
			string scriptPath = Path.Combine(_tempDirectory, "native arguments.ps1");
			File.WriteAllText(scriptPath, "[Console]::WriteLine((ConvertTo-Json -InputObject $args -Compress))", Encoding.ASCII);
			string powershell = Path.Combine(Environment.SystemDirectory, "WindowsPowerShell", "v1.0", "powershell.exe");
			string[] forwardedArguments = { "directory with spaces\\", String.Empty, "second argument", "tab\targument\\", "\\\\" };
			ToolExtensionProcessRunner runner = CreateRunner();
			using CancellationTokenSource cancellationSource = CancellationTokenSource.CreateLinkedTokenSource(TestContext.Current.CancellationToken);
			cancellationSource.CancelAfter(TimeSpan.FromSeconds(5));

			ToolExtensionProcessResult result = await runner.RunAsync("cmd.exe", new[] { "/d", "/e:on", "/v:on", "/r", powershell, "-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass", "-File", scriptPath }.Concat(forwardedArguments).ToArray(), cancellationSource.Token);

			Assert.True(result.Started);
			Assert.Equal(0, result.ExitCode);
			Assert.Equal(forwardedArguments, JsonSerializer.Deserialize<string[]>(result.StandardOutput));
			Assert.Empty(result.StandardError);
		}

		[Theory(Skip = "Uses Windows command-shell fixtures.", SkipUnless = nameof(IsWindows))]
		[InlineData(".cmd")]
		[InlineData(".bat")]
		public async Task ExplicitQuotedBatchPathStartsWithoutPathLookup(string extension)
		{
			string command = CreateBatchHost(Path.Combine(_tempDirectory, "quoted host"), "echo quoted-host\r\nexit /b 0\r\n", extension);
			ToolExtensionProcessRunner runner = CreateRunner();

			ToolExtensionProcessResult result = await runner.RunAsync("cmd.exe", new[] { "/d", "/c", $"\"{command}\"" }, TestContext.Current.CancellationToken);

			Assert.True(result.Started);
			Assert.Equal(0, result.ExitCode);
			Assert.Equal("quoted-host\r\n", result.StandardOutput);
		}

		[Fact(Skip = "Uses Windows command-shell fixtures.", SkipUnless = nameof(IsWindows))]
		public async Task NpmBatchHostForwardsTrailingBackslashesEmptyAndWhitespaceArguments()
		{
			string npmDirectory = Path.Combine(_tempDirectory, "npm arguments");
			string powershell = Path.Combine(Environment.SystemDirectory, "WindowsPowerShell", "v1.0", "powershell.exe");
			CreateBatchHost(npmDirectory, $"\"{powershell}\" -NoProfile -NonInteractive -ExecutionPolicy Bypass -File \"%~dp0arguments.ps1\" %*\r\nexit /b %ERRORLEVEL%\r\n");
			File.WriteAllText(Path.Combine(npmDirectory, "arguments.ps1"), "[Console]::WriteLine((ConvertTo-Json -InputObject $args -Compress))", Encoding.ASCII);
			ToolExtensionProcessRunner runner = CreateRunner(userPath: npmDirectory);
			string[] forwardedArguments = { "directory with spaces\\", String.Empty, "second argument", "tab\targument\\", "\\\\" };

			ToolExtensionProcessResult result = await ((IToolExtensionProcessRunner)runner).RunAsync("cmd.exe", new[] { "/d", "/c", "claude.cmd" }.Concat(forwardedArguments).ToArray(), true, TestContext.Current.CancellationToken);

			Assert.True(result.Started);
			Assert.Equal(0, result.ExitCode);
			Assert.Equal(forwardedArguments, JsonSerializer.Deserialize<string[]>(result.StandardOutput));
			Assert.Empty(result.StandardError);
		}

		[Theory(Skip = "Uses Windows command-shell fixtures.", SkipUnless = nameof(IsWindows))]
		[InlineData(".cmd", "/v:off")]
		[InlineData(".bat", "/v:off")]
		[InlineData(".cmd", "/v:on")]
		[InlineData(".bat", "/v:on")]
		public async Task BatchHostPreservesTrailingBackslashesInDirectParameters(string extension, string delayedExpansion)
		{
			string hostPath = CreateBatchHost(Path.Combine(_tempDirectory, "direct arguments !"), "echo [%~1] [%~2] [%~3] [%~4]\r\nexit /b 0\r\n", extension);
			ToolExtensionProcessRunner runner = CreateRunner();
			string[] forwardedArguments = { "C:\\dir\\", "directory with spaces\\", String.Empty, "\\\\" };

			ToolExtensionProcessResult result = await runner.RunAsync("cmd.exe", new[] { "/d", "/q", "/e:on", delayedExpansion, "/c", hostPath }.Concat(forwardedArguments).ToArray(), TestContext.Current.CancellationToken);

			Assert.True(result.Started);
			Assert.Equal(0, result.ExitCode);
			Assert.Equal("[C:\\dir\\] [directory with spaces\\] [] [\\\\]\r\n", result.StandardOutput);
			Assert.Empty(result.StandardError);
		}

		[Theory(Skip = "Uses Windows command-shell fixtures.", SkipUnless = nameof(IsWindows))]
		[InlineData("/c echo prefix-marker & rem")]
		[InlineData("/d /e:off")]
		[InlineData("/k")]
		[InlineData("/K")]
		[InlineData("/d/k")]
		[InlineData("/d/K")]
		public async Task BatchRunnerRejectsUnsafePrefixBeforeStartingHost(string prefix)
		{
			string hostDirectory = Path.Combine(_tempDirectory, "prefix arguments");
			string hostPath = CreateBatchHost(hostDirectory, "echo started>\"%~dp0started.txt\"\r\nexit /b 0\r\n");
			ToolExtensionProcessRunner runner = CreateRunner();
			using CancellationTokenSource cancellationSource = CancellationTokenSource.CreateLinkedTokenSource(TestContext.Current.CancellationToken);
			cancellationSource.CancelAfter(TimeSpan.FromSeconds(5));

			ToolExtensionProcessResult result = await runner.RunAsync("cmd.exe", new[] { "/d", prefix, "/c", hostPath }, cancellationSource.Token);

			Assert.False(result.Started);
			Assert.Contains("prefix", result.StartErrorMessage, StringComparison.OrdinalIgnoreCase);
			Assert.False(File.Exists(Path.Combine(hostDirectory, "started.txt")));
		}

		[Theory(Skip = "Uses Windows command-shell fixtures.", SkipUnless = nameof(IsWindows))]
		[InlineData("percent", "prefix%UNREAL_TOOLBOX_BATCH_REVIEW_SENTINEL%suffix", false)]
		[InlineData("quote", "a\"&echo quote-marker&rem \"", false)]
		[InlineData("newline", "first\r\nsecond", false)]
		[InlineData("percent", "prefix%UNREAL_TOOLBOX_BATCH_REVIEW_SENTINEL%suffix", true)]
		[InlineData("quote", "a\"&echo quote-marker&rem \"", true)]
		[InlineData("newline", "first\r\nsecond", true)]
		public async Task BatchRunnerRejectsUnsafeArgumentsBeforeStartingHost(string caseName, string argument, bool extensionless)
		{
			string hostDirectory = Path.Combine(_tempDirectory, caseName);
			string hostPath = CreateBatchHost(hostDirectory, "echo started>\"%~dp0started.txt\"\r\nexit /b 0\r\n");
			string command = extensionless ? Path.ChangeExtension(hostPath, null) : hostPath;
			ToolExtensionProcessRunner runner = CreateRunner();
			using CancellationTokenSource cancellationSource = CancellationTokenSource.CreateLinkedTokenSource(TestContext.Current.CancellationToken);
			cancellationSource.CancelAfter(TimeSpan.FromSeconds(5));

			ToolExtensionProcessResult result = await runner.RunAsync("cmd.exe", new[] { "/d", "/c", command, argument }, cancellationSource.Token);

			Assert.False(result.Started);
			Assert.Equal(-1, result.ExitCode);
			Assert.Contains("unsafe for cmd.exe", result.StartErrorMessage, StringComparison.Ordinal);
			Assert.False(File.Exists(Path.Combine(hostDirectory, "started.txt")));
		}

		[Theory(Skip = "Uses Windows command-shell fixtures.", SkipUnless = nameof(IsWindows))]
		[InlineData(".cmd", "extensionless with spaces", false)]
		[InlineData(".bat", "extensionless with spaces", false)]
		[InlineData(".cmd", "extensionless (fixture) & 100% ! ^", false)]
		[InlineData(".bat", "extensionless (fixture) & 100% ! ^", false)]
		[InlineData(".cmd", "%SystemRoot%", false)]
		[InlineData(".bat", "%SystemRoot%", false)]
		[InlineData(".cmd", "extensionless with spaces", true)]
		public async Task CommandShellPreservesValidExtensionlessBatchCommand(string extension, string directory, bool usePlaceholder)
		{
			string hostPath = CreateBatchHost(Path.Combine(_tempDirectory, directory), "echo [%~1] [%~2]\r\nexit /b 17\r\n", extension);
			ToolExtensionProcessRunner runner = CreateRunner();
			string command = Path.ChangeExtension(hostPath, null);
			if (usePlaceholder)
			{
				string? tempDirectory = Environment.GetEnvironmentVariable("TEMP");
				Assert.NotNull(tempDirectory);
				command = Path.Combine("%TEMP%", Path.GetRelativePath(tempDirectory, command));
				Assert.StartsWith("%TEMP%", command, StringComparison.Ordinal);
			}

			ToolExtensionProcessResult result = await runner.RunAsync("cmd.exe", new[] { "/d", "/c", command, "plugin", "argument with spaces" }, TestContext.Current.CancellationToken);

			Assert.True(result.Started);
			Assert.Equal(17, result.ExitCode);
			Assert.Equal("[plugin] [argument with spaces]\r\n", result.StandardOutput);
			Assert.Empty(result.StandardError);
		}

		[Theory(Skip = "Uses Windows command-shell fixtures.", SkipUnless = nameof(IsWindows))]
		[InlineData("/c")]
		[InlineData("/r")]
		[InlineData("/d/c")]
		[InlineData("/q/e:on/r")]
		public async Task BatchRunnerPreservesHostAttachedToCommandSelector(string selector)
		{
			string hostPath = CreateBatchHost(Path.Combine(_tempDirectory, "attached (fixture) & spaces"), "echo [%~1] [%~2]\r\nexit /b 17\r\n");
			ToolExtensionProcessRunner runner = CreateRunner();

			ToolExtensionProcessResult result = await runner.RunAsync("cmd.exe", new[] { $"{selector}\"{hostPath}\"", "plugin", "argument with spaces" }, TestContext.Current.CancellationToken);

			Assert.True(result.Started);
			Assert.Equal(17, result.ExitCode);
			Assert.Equal("[plugin] [argument with spaces]\r\n", result.StandardOutput);
			Assert.Empty(result.StandardError);
		}

		[Theory(Skip = "Uses Windows command-shell fixtures.", SkipUnless = nameof(IsWindows))]
		[InlineData("/c")]
		[InlineData("/r")]
		[InlineData("/d/c")]
		[InlineData("/d/r")]
		public async Task CommandShellPreservesBuiltInCommandAttachedToSelector(string selector)
		{
			ToolExtensionProcessRunner runner = CreateRunner();

			ToolExtensionProcessResult result = await runner.RunAsync("cmd.exe", new[] { $"{selector}echo", "built-in-host" }, TestContext.Current.CancellationToken);

			Assert.True(result.Started);
			Assert.Equal(0, result.ExitCode);
			Assert.Equal("built-in-host\r\n", result.StandardOutput);
			Assert.Empty(result.StandardError);
		}

		[Theory(Skip = "Uses Windows command-shell fixtures.", SkipUnless = nameof(IsWindows))]
		[InlineData("/r")]
		[InlineData("/R")]
		[InlineData("/d/c")]
		[InlineData("/D/C")]
		[InlineData("/d/r")]
		[InlineData("/q/e:on/c")]
		[InlineData("/k")]
		[InlineData("/K")]
		[InlineData("/d/k")]
		[InlineData("/d/K")]
		public async Task BatchRunnerRejectsUnsafeArgumentsForCommandSelectors(string selector)
		{
			string hostDirectory = Path.Combine(_tempDirectory, "selector arguments");
			string hostPath = CreateBatchHost(hostDirectory, "echo started>\"%~dp0started.txt\"\r\nexit /b 0\r\n");
			ToolExtensionProcessRunner runner = CreateRunner();
			using CancellationTokenSource cancellationSource = CancellationTokenSource.CreateLinkedTokenSource(TestContext.Current.CancellationToken);
			cancellationSource.CancelAfter(TimeSpan.FromSeconds(5));

			ToolExtensionProcessResult result = await runner.RunAsync("cmd.exe", new[] { "/d", selector, hostPath, "a&echo selector-marker" }, cancellationSource.Token);

			Assert.False(result.Started);
			Assert.Equal(-1, result.ExitCode);
			Assert.Contains("cmd.exe", result.StartErrorMessage, StringComparison.Ordinal);
			Assert.False(File.Exists(Path.Combine(hostDirectory, "started.txt")));
		}

		[Theory(Skip = "Uses Windows command-shell fixtures.", SkipUnless = nameof(IsWindows))]
		[InlineData("/k")]
		[InlineData("/K")]
		[InlineData("/d/k")]
		[InlineData("/d/K")]
		public async Task BatchRunnerRejectsKeepOpenSelector(string selector)
		{
			string hostDirectory = Path.Combine(_tempDirectory, "keep open selector");
			string hostPath = CreateBatchHost(hostDirectory, "echo started>\"%~dp0started.txt\"\r\nexit /b 0\r\n");
			ToolExtensionProcessRunner runner = CreateRunner();
			using CancellationTokenSource cancellationSource = CancellationTokenSource.CreateLinkedTokenSource(TestContext.Current.CancellationToken);
			cancellationSource.CancelAfter(TimeSpan.FromSeconds(5));

			ToolExtensionProcessResult result = await runner.RunAsync("cmd.exe", new[] { selector, hostPath, "plugin" }, cancellationSource.Token);

			Assert.False(result.Started);
			Assert.Contains("prefix", result.StartErrorMessage, StringComparison.OrdinalIgnoreCase);
			Assert.False(File.Exists(Path.Combine(hostDirectory, "started.txt")));
		}

		[Theory(Skip = "Uses Windows command-shell fixtures.", SkipUnless = nameof(IsWindows))]
		[InlineData("/c")]
		[InlineData("/r")]
		[InlineData("/R")]
		[InlineData("/d/c")]
		[InlineData("/D/R")]
		[InlineData("/q/e:on/c")]
		[InlineData("/t:0c/c")]
		public async Task BatchRunnerPreservesSupportedCommandSelectors(string selector)
		{
			string hostPath = CreateBatchHost(Path.Combine(_tempDirectory, "selector (fixture) & 100% ! ^"), "echo [%~1] [%~2] [%~3] [%~4]\r\nexit /b 17\r\n");
			ToolExtensionProcessRunner runner = CreateRunner();
			using CancellationTokenSource cancellationSource = CancellationTokenSource.CreateLinkedTokenSource(TestContext.Current.CancellationToken);
			cancellationSource.CancelAfter(TimeSpan.FromSeconds(5));

			ToolExtensionProcessResult result = await runner.RunAsync("cmd.exe", new[] { "/d", "/e:on", "/v:on", selector, hostPath, "plugin", "argument with spaces\\", String.Empty, "tab\targument" }, cancellationSource.Token);

			Assert.True(result.Started);
			Assert.Equal(17, result.ExitCode);
			Assert.Equal("[plugin] [argument with spaces\\] [] [tab\targument]\r\n", result.StandardOutput);
			Assert.Empty(result.StandardError);
		}

		[Theory(Skip = "Uses Windows command-shell fixtures.", SkipUnless = nameof(IsWindows))]
		[InlineData(".cmd", "process")]
		[InlineData(".bat", "process")]
		[InlineData(".cmd", "user")]
		[InlineData(".bat", "machine")]
		public async Task CommandShellResolvesExtensionlessBatchHostFromPath(string extension, string pathSource)
		{
			string hostDirectory = Path.Combine(_tempDirectory, "PATH (fixture) & spaces");
			CreateBatchHost(hostDirectory, "echo [%~1] [%~2]\r\nexit /b 17\r\n", extension);
			ToolExtensionProcessRunner runner = CreateRunner(
				processPath: pathSource == "process" ? hostDirectory : null,
				userPath: pathSource == "user" ? hostDirectory : null,
				machinePath: pathSource == "machine" ? hostDirectory : null);

			ToolExtensionProcessResult result = await runner.RunAsync("cmd.exe", new[] { "/d", "/c", "claude", "plugin", "argument with spaces" }, TestContext.Current.CancellationToken);

			Assert.True(result.Started);
			Assert.Equal(17, result.ExitCode);
			Assert.Equal("[plugin] [argument with spaces]\r\n", result.StandardOutput);
			Assert.Empty(result.StandardError);
		}

		[Fact(Skip = "Uses Windows executable fixtures.", SkipUnless = nameof(IsWindows))]
		public async Task CommandShellPreservesNativeExtensionlessCommand()
		{
			string inputPath = Path.Combine(_tempDirectory, "native input.txt");
			File.WriteAllText(inputPath, "native-host\r\n", Encoding.ASCII);
			ToolExtensionProcessRunner runner = CreateRunner();
			string command = Path.Combine(Environment.SystemDirectory, "findstr");

			ToolExtensionProcessResult result = await runner.RunAsync("cmd.exe", new[] { "/d", "/c", command, "native-host", inputPath }, TestContext.Current.CancellationToken);

			Assert.True(result.Started);
			Assert.Equal(0, result.ExitCode);
			Assert.Equal("native-host\r\n", result.StandardOutput);
			Assert.Empty(result.StandardError);
		}

		[Theory(Skip = "Uses Windows command-shell fixtures.", SkipUnless = nameof(IsWindows))]
		[InlineData(".cmd", false)]
		[InlineData(".bat", false)]
		[InlineData(".cmd", true)]
		[InlineData(".bat", true)]
		public async Task BatchRunnerPreservesLiteralEnvironmentVariableSequenceInPath(string extension, bool usePathLookup)
		{
			Assert.NotEqual("%SystemRoot%", Environment.ExpandEnvironmentVariables("%SystemRoot%"));
			string hostDirectory = Path.Combine(_tempDirectory, "%SystemRoot%");
			string hostPath = CreateBatchHost(hostDirectory, "echo literal-host\r\nexit /b 17\r\n", extension);
			ToolExtensionProcessRunner runner = CreateRunner(processPath: usePathLookup ? hostDirectory : null);
			string command = usePathLookup ? Path.GetFileName(hostPath) : hostPath;

			ToolExtensionProcessResult result = await runner.RunAsync("cmd.exe", new[] { "/d", "/c", command }, TestContext.Current.CancellationToken);

			Assert.True(result.Started);
			Assert.Equal(17, result.ExitCode);
			Assert.Equal("literal-host\r\n", result.StandardOutput);
			Assert.Empty(result.StandardError);
		}

		[Fact(Skip = "Uses Windows executable fixtures.", SkipUnless = nameof(IsWindows))]
		public async Task NativeRunnerPreservesLiteralEnvironmentVariableSequenceInPath()
		{
			Assert.NotEqual("%SystemRoot%", Environment.ExpandEnvironmentVariables("%SystemRoot%"));
			string hostDirectory = Path.Combine(_tempDirectory, "%SystemRoot%");
			CreateNativeHost(hostDirectory);
			ToolExtensionProcessRunner runner = CreateRunner();

			ToolExtensionProcessResult result = await runner.RunAsync(Path.Combine(hostDirectory, "claude.exe"), new[] { "/d", "/c", "echo", "literal-host" }, TestContext.Current.CancellationToken);

			Assert.True(result.Started);
			Assert.Equal(0, result.ExitCode);
			Assert.Equal("literal-host\r\n", result.StandardOutput);
			Assert.Empty(result.StandardError);
		}

		[Fact(Skip = "Uses Windows executable fixtures.", SkipUnless = nameof(IsWindows))]
		public async Task NativeRunnerResolvesEnvironmentPlaceholderPath()
		{
			ToolExtensionProcessRunner runner = CreateRunner();
			string command = Path.Combine("%SystemRoot%", "System32", "cmd.exe");

			ToolExtensionProcessResult result = await runner.RunAsync(command, new[] { "/d", "/c", "echo", "placeholder-host" }, TestContext.Current.CancellationToken);

			Assert.True(result.Started);
			Assert.Equal(0, result.ExitCode);
			Assert.Equal("placeholder-host\r\n", result.StandardOutput);
			Assert.Empty(result.StandardError);
		}

		[Theory(Skip = "Uses Windows command-shell fixtures.", SkipUnless = nameof(IsWindows))]
		[InlineData(".cmd")]
		[InlineData(".bat")]
		public async Task BatchRunnerResolvesEnvironmentPlaceholderPath(string extension)
		{
			string hostPath = CreateBatchHost(Path.Combine(_tempDirectory, "placeholder host"), "echo placeholder-host\r\nexit /b 17\r\n", extension);
			string? tempDirectory = Environment.GetEnvironmentVariable("TEMP");
			Assert.NotNull(tempDirectory);
			string command = Path.Combine("%TEMP%", Path.GetRelativePath(tempDirectory, hostPath));
			Assert.StartsWith("%TEMP%", command, StringComparison.Ordinal);
			ToolExtensionProcessRunner runner = CreateRunner();

			ToolExtensionProcessResult result = await runner.RunAsync("cmd.exe", new[] { "/d", "/c", command }, TestContext.Current.CancellationToken);

			Assert.True(result.Started);
			Assert.Equal(17, result.ExitCode);
			Assert.Equal("placeholder-host\r\n", result.StandardOutput);
			Assert.Empty(result.StandardError);
		}

		[Fact(Skip = "Uses Windows executable fixtures.", SkipUnless = nameof(IsWindows))]
		public async Task NativeRunnerPreservesPercentAndQuoteArguments()
		{
			string scriptPath = Path.Combine(_tempDirectory, "native-arguments.ps1");
			File.WriteAllText(scriptPath, "[Console]::WriteLine((ConvertTo-Json -InputObject $args -Compress))", Encoding.ASCII);
			string powershell = Path.Combine(Environment.SystemDirectory, "WindowsPowerShell", "v1.0", "powershell.exe");
			string[] forwardedArguments = { "prefix%UNREAL_TOOLBOX_BATCH_REVIEW_SENTINEL%suffix", "quote\" & punctuation!^()" };
			ToolExtensionProcessRunner runner = CreateRunner();

			ToolExtensionProcessResult result = await runner.RunAsync(powershell, new[] { "-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass", "-File", scriptPath }.Concat(forwardedArguments).ToArray(), TestContext.Current.CancellationToken);

			Assert.True(result.Started);
			Assert.Equal(0, result.ExitCode);
			Assert.Equal(forwardedArguments, JsonSerializer.Deserialize<string[]>(result.StandardOutput));
			Assert.Empty(result.StandardError);
		}

		[Theory(Skip = "Uses Windows command-shell fixtures.", SkipUnless = nameof(IsWindows))]
		[InlineData("claude.cmd")]
		[InlineData("missing-host.cmd")]
		[InlineData("missing-host.bat")]
		public async Task MissingBatchHostDoesNotStartAnAvailableShell(string command)
		{
			ToolExtensionProcessRunner runner = CreateRunner();

			ToolExtensionProcessResult result = await runner.RunAsync("cmd.exe", new[] { "/d", "/c", command }, TestContext.Current.CancellationToken);

			Assert.False(result.Started);
			Assert.Equal(-1, result.ExitCode);
			Assert.Contains(command, result.StartErrorMessage);
			Assert.Empty(result.StandardOutput);
			Assert.Empty(result.StandardError);
		}

		[Theory(Skip = "Uses Windows executable fixtures.", SkipUnless = nameof(IsWindows))]
		[InlineData("claude")]
		[InlineData("claude.exe")]
		public async Task MissingNativeHostDoesNotFallBackToAmbientUserInstallation(string command)
		{
			ToolExtensionProcessRunner runner = CreateRunner();

			ToolExtensionProcessResult result = await runner.RunAsync(command, Array.Empty<string>(), TestContext.Current.CancellationToken);

			Assert.False(result.Started);
			Assert.Equal(-1, result.ExitCode);
			Assert.Contains(command, result.StartErrorMessage);
		}

		[Fact]
		public async Task AlreadyCancelledCommandDoesNotDiscoverOrStartAHost()
		{
			ToolExtensionProcessRunner runner = new ToolExtensionProcessRunner(NullLogger<ToolExtensionProcessRunner>.Instance,
				_ => throw new InvalidOperationException("Discovery must not run after cancellation."), UserProfileDirectory);
			using CancellationTokenSource cancellationSource = new CancellationTokenSource();
			cancellationSource.Cancel();

			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => runner.RunAsync("claude", Array.Empty<string>(), cancellationSource.Token));
		}

		[Theory(Skip = "Uses Windows command-shell fixtures.", SkipUnless = nameof(IsWindows))]
		[InlineData("claude")]
		[InlineData("codex")]
		[InlineData("copilot")]
		public async Task ProviderUsesSameNpmHostForQueryInstallUpdateAndUninstall(string command)
		{
			string npmDirectory = Path.Combine(_tempDirectory, "npm installation");
			string hostPath = CreateBatchHost(npmDirectory,
				"echo %*>>\"%~dp0calls.txt\"\r\n"
				+ "if \"%~1\"==\"plugin\" if \"%~2\"==\"list\" echo [{\"id\":\"fixture-plugin@fixture-marketplace\",\"version\":\"1.2.3\",\"scope\":\"user\"}]\r\n"
				+ "exit /b 0\r\n", fileName: command);
			// npm also creates a POSIX shim that Windows cannot launch directly.
			File.WriteAllText(Path.Combine(npmDirectory, command), "#!/bin/sh\n");
			ToolExtensionProcessRunner runner = CreateRunner(userPath: npmDirectory);
			ConfiguredToolExtensionProvider provider = CreateProvider(runner, command);
			ToolExtensionInfo extension = CreateExtension();

			Assert.Equal(ToolExtensionStateKind.Installed, (await provider.GetStateAsync(extension, TestContext.Current.CancellationToken)).Kind);
			Assert.True((await provider.InstallAsync(extension, TestContext.Current.CancellationToken)).Success);
			Assert.True((await provider.UpdateAsync(extension, TestContext.Current.CancellationToken)).Success);
			Assert.True((await provider.UninstallAsync(extension, TestContext.Current.CancellationToken)).Success);

			string[] commands = File.ReadAllLines(Path.Combine(Path.GetDirectoryName(hostPath)!, "calls.txt"));
			Assert.Equal(new[]
			{
				"\"plugin\" \"list\" \"--json\"",
				"\"plugin\" \"marketplace\" \"add\" \"https://example.invalid/marketplace.git\"",
				"\"plugin\" \"marketplace\" \"update\" \"fixture-marketplace\"",
				"\"plugin\" \"install\" \"fixture-plugin@fixture-marketplace\" \"--scope\" \"user\"",
				"\"plugin\" \"list\" \"--json\"",
				"\"plugin\" \"list\" \"--json\"",
				"\"plugin\" \"marketplace\" \"add\" \"https://example.invalid/marketplace.git\"",
				"\"plugin\" \"marketplace\" \"update\" \"fixture-marketplace\"",
				"\"plugin\" \"update\" \"fixture-plugin@fixture-marketplace\" \"--scope\" \"user\"",
				"\"plugin\" \"list\" \"--json\"",
				"\"plugin\" \"uninstall\" \"fixture-plugin@fixture-marketplace\" \"--scope\" \"user\" \"-y\"",
			}, commands);
		}

		[AvaloniaFact(Skip = "Uses Windows command-shell fixtures.", SkipUnless = nameof(IsWindows))]
		public async Task MissingHostShowsClaudeSetupAndClassifiesInstallFailure()
		{
			ToolExtensionProcessRunner runner = CreateRunner();
			ConfiguredToolExtensionProvider provider = CreateProvider(runner);
			ToolExtensionManager manager = new ToolExtensionManager(new[] { provider }, runner, new ToolExtensionHostRegistry(new[] { CreateHostInfo() }));
			ToolExtensionInfo extension = CreateExtension();

			ToolExtensionState state = await manager.GetStateAsync(extension, TestContext.Current.CancellationToken);
			ToolExtensionInstallResult result = await manager.InstallAsync(extension, TestContext.Current.CancellationToken);
			using ToolExtensionItemViewModel viewModel = new ToolExtensionItemViewModel(extension, manager);
			TaskCompletionSource refreshCompletion = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			PropertyChangedEventHandler refreshHandler = (_, eventArgs) =>
			{
				if (eventArgs.PropertyName == nameof(viewModel.ShowManageOpenSetup) && viewModel.StatusText == "Requires Claude Code")
				{
					refreshCompletion.TrySetResult();
				}
			};
			viewModel.PropertyChanged += refreshHandler;
			try
			{
				viewModel.EnsureStateRefreshStarted();
				await refreshCompletion.Task.WaitAsync(TimeSpan.FromSeconds(10), TestContext.Current.CancellationToken);
			}
			finally
			{
				viewModel.PropertyChanged -= refreshHandler;
			}

			Assert.Equal(ToolExtensionStateKind.ProviderMissing, state.Kind);
			Assert.False(result.Success);
			Assert.Equal(ToolboxTelemetryErrorKind.MissingHost, result.ErrorKind);
			Assert.Null(result.ExitCode);
			Assert.Contains("Register Claude plugin marketplace", result.Message);
			Assert.Equal("Requires Claude Code", viewModel.StatusText);
			Assert.Equal("Install Claude Code", viewModel.ActionText);
			Assert.True(viewModel.ShowAction);
			Assert.True(viewModel.IsActionEnabled);
		}

		[Fact(Skip = "Uses Windows command-shell fixtures.", SkipUnless = nameof(IsWindows))]
		public async Task GenuineCommandFailureRetainsExitCodeAndDiagnosticOutput()
		{
			string npmDirectory = Path.Combine(_tempDirectory, "failing npm host");
			CreateBatchHost(npmDirectory, "echo command-output\r\necho marketplace unavailable 1>&2\r\nexit /b 23\r\n");
			ToolExtensionProcessRunner runner = CreateRunner(userPath: npmDirectory);
			ToolExtensionProcessResult processResult = await runner.RunAsync("cmd.exe", new[] { "/d", "/c", "claude.cmd", "plugin", "marketplace", "add" }, TestContext.Current.CancellationToken);
			ConfiguredToolExtensionProvider provider = CreateProvider(runner);

			ToolExtensionState state = await provider.GetStateAsync(CreateExtension(), TestContext.Current.CancellationToken);
			ToolExtensionInstallResult result = await provider.InstallAsync(CreateExtension(), TestContext.Current.CancellationToken);

			Assert.True(processResult.Started);
			Assert.Equal(23, processResult.ExitCode);
			Assert.Equal("command-output\r\n", processResult.StandardOutput);
			Assert.Equal("marketplace unavailable \r\n", processResult.StandardError);
			Assert.Equal(ToolExtensionStateKind.Unknown, state.Kind);
			Assert.False(result.Success);
			Assert.Equal(ToolboxTelemetryErrorKind.ProcessFailed, result.ErrorKind);
			Assert.Equal(23, result.ExitCode);
			Assert.Contains("Register Claude plugin marketplace failed with exit code 23: marketplace unavailable", result.Message);
		}

		[AvaloniaFact]
		public void FailedInstallOffersRetryAndRepeatsInstallation()
		{
			FailedInstallManager manager = new FailedInstallManager();
			using ToolExtensionItemViewModel viewModel = new ToolExtensionItemViewModel(CreateExtension(), manager);

			for (int attempt = 0; attempt < 2; attempt++)
			{
				viewModel.InstallAsync();

				Assert.Equal("Install failed", viewModel.StatusText);
				Assert.Contains("exit code 23: marketplace unavailable", viewModel.DetailText);
				Assert.Equal("Retry", viewModel.ActionText);
				Assert.True(viewModel.IsActionEnabled);
			}

			Assert.Equal(2, manager.InstallCallCount);
		}

		sealed class FailedInstallManager : IToolExtensionManager
		{
			public int InstallCallCount { get; private set; }
			public bool CanInstall(ToolExtensionInfo extension) => true;
			public bool CanUninstall(ToolExtensionInfo extension) => false;
			public bool CanInstallHost(ToolExtensionInfo extension) => false;
			public ToolExtensionHostInfo? GetHostInfo(ToolExtensionInfo extension) => CreateHostInfo();
			public Task<ToolExtensionState> GetStateAsync(ToolExtensionInfo extension, CancellationToken cancellationToken)
				=> Task.FromResult(ToolExtensionState.NotInstalled);
			public void InvalidateStateCache()
			{
			}

			public Task<ToolExtensionInstallResult> InstallAsync(ToolExtensionInfo extension, CancellationToken cancellationToken)
			{
				InstallCallCount++;
				return Task.FromResult(new ToolExtensionInstallResult(false, "Register Claude plugin marketplace failed with exit code 23: marketplace unavailable") { ExitCode = 23 });
			}

			public Task<ToolExtensionInstallResult> UpdateAsync(ToolExtensionInfo extension, CancellationToken cancellationToken)
				=> throw new InvalidOperationException("Retry must repeat installation.");
			public Task<ToolExtensionInstallResult> UninstallAsync(ToolExtensionInfo extension, CancellationToken cancellationToken)
				=> throw new InvalidOperationException("Retry must repeat installation.");
			public Task<ToolExtensionInstallResult> InstallHostAsync(ToolExtensionInfo extension, CancellationToken cancellationToken)
				=> throw new InvalidOperationException("Retry must repeat installation.");
		}

		ToolExtensionProcessRunner CreateRunner(string? processPath = null, string? userPath = null, string? machinePath = null, string? workingDirectory = null)
		{
			string? ReadPath(EnvironmentVariableTarget target) => target switch
			{
				EnvironmentVariableTarget.Process => processPath,
				EnvironmentVariableTarget.User => userPath,
				EnvironmentVariableTarget.Machine => machinePath,
				_ => null,
			};
			return new ToolExtensionProcessRunner(NullLogger<ToolExtensionProcessRunner>.Instance,
				fileNames => ToolCommand.ResolveExistingExecutable(_tempDirectory, workingDirectory ?? Environment.SystemDirectory, fileNames, ReadPath, (_, _, _) => null),
				UserProfileDirectory);
		}

		static void CreateNativeHost(string directory)
		{
			Directory.CreateDirectory(directory);
			File.Copy(Path.Combine(Environment.SystemDirectory, "cmd.exe"), Path.Combine(directory, "claude.exe"));
		}

		static string CreateBatchHost(string directory, string body, string extension = ".cmd", string fileName = "claude")
		{
			Directory.CreateDirectory(directory);
			string command = Path.Combine(directory, $"{fileName}{extension}");
			File.WriteAllText(command, "@echo off\r\n" + body, Encoding.ASCII);
			return command;
		}

		static ConfiguredToolExtensionProvider CreateProvider(ToolExtensionProcessRunner runner, string command = "claude")
			=> new ConfiguredToolExtensionProvider(runner, NullToolExtensionInstallStateStore.Instance, new[] { CreateHostInfo(command) }, NullLogger<ConfiguredToolExtensionProvider>.Instance);

		static ToolExtensionInfo CreateExtension()
			=> new ToolExtensionInfo { Host = "claudeCode", Kind = "claudePlugin", Id = "fixture-plugin", DisplayName = "Fixture Plugin", Management = "install", Version = "1.2.3" };

		static ToolExtensionHostInfo CreateHostInfo(string command = "claude")
		{
			return new ToolExtensionHostInfo
			{
				Host = "claudeCode",
				DisplayName = "Claude Code",
				MissingStatusText = "Requires Claude Code",
				InstallActionText = "Install Claude Code",
				SetupUrl = "https://example.invalid/claude-setup",
				Adapter = new ToolExtensionHostAdapterDeploySettings
				{
					Type = "command",
					SupportedKinds = new List<string> { "claudePlugin" },
					Commands = new List<ToolExtensionCommandCandidateDeploySettings>
					{
						new ToolExtensionCommandCandidateDeploySettings { FileName = command },
						new ToolExtensionCommandCandidateDeploySettings { FileName = "cmd.exe", Platform = "windows", Arguments = new List<string> { "/d", "/c", $"{command}.cmd" } },
					},
					InstallTargets = new List<ToolExtensionInstallTargetDeploySettings> { new ToolExtensionInstallTargetDeploySettings { Kind = "claudePlugin", Template = "$(id)@fixture-marketplace" } },
					Query = new ToolExtensionCommandDeploySettings { Name = "Query Claude plugins", Arguments = new List<string> { "plugin", "list", "--json" }, Parser = "jsonArray", IdTemplate = "$(installTarget)" },
					PreInstall = new List<ToolExtensionCommandDeploySettings>
					{
						new ToolExtensionCommandDeploySettings { Name = "Register Claude plugin marketplace", Arguments = new List<string> { "plugin", "marketplace", "add", "https://example.invalid/marketplace.git" } },
						new ToolExtensionCommandDeploySettings { Name = "Refresh Claude plugin marketplace", Arguments = new List<string> { "plugin", "marketplace", "update", "fixture-marketplace" } },
					},
					Install = new ToolExtensionCommandDeploySettings { Name = "Install Claude plugin", Arguments = new List<string> { "plugin", "install", "$(installTarget)", "--scope", "user" } },
					Update = new ToolExtensionCommandDeploySettings { Name = "Update Claude plugin", Arguments = new List<string> { "plugin", "update", "$(installTarget)", "--scope", "user" } },
					Uninstall = new ToolExtensionCommandDeploySettings { Name = "Uninstall Claude plugin", Arguments = new List<string> { "plugin", "uninstall", "$(installTarget)", "--scope", "user", "-y" } },
				},
			};
		}
	}
}
