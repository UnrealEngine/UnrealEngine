// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

extern alias ToolboxCli;

using System;
using System.Diagnostics;
using System.IO;
using System.IO.Pipes;
using System.Text;
using System.Text.Json;
using System.Threading.Tasks;
using Xunit;
using CliProgram = ToolboxCli::UnrealToolbox.Cli.Program;

namespace UnrealToolbox.Tests
{
	public class ManagedToolLaunchLifetimeTests
	{
		public static bool IsWindows => OperatingSystem.IsWindows();
		static string CliExecutable => Path.ChangeExtension(typeof(CliProgram).Assembly.Location, ".exe");
		static string FixtureExecutable => Path.Combine(AppContext.BaseDirectory, "LauncherFixtures", "Child", "UnrealToolbox.LauncherTestChild.exe");
		const string ToolId = "lifetime-test";

		[Theory(Skip = "Requires native Windows processes.", SkipUnless = nameof(IsWindows))]
		[InlineData(false)]
		[InlineData(true)]
		public async Task ExternalInterpreterRemainsProtectedAfterLaunchingHostExits(bool killHost)
		{
			using LifetimeEnvironment environment = new LifetimeEnvironment();
			ProcessStartInfo hostInfo = new ProcessStartInfo(FixtureExecutable)
			{
				UseShellExecute = false, CreateNoWindow = true,
				RedirectStandardInput = true, RedirectStandardOutput = true, RedirectStandardError = true,
			};
			foreach (string argument in new[] { "--lease-host", CliExecutable, environment.DataDir, ToolId,
				environment.Command.FileName, environment.Command.WorkingDirectory })
			{
				hostInfo.ArgumentList.Add(argument);
			}
			foreach (string argument in environment.Command.ArgumentList)
			{
				hostInfo.ArgumentList.Add(argument);
			}
			using Process host = Process.Start(hostInfo)!;
			Process? helper = null;
			Process? child = null;
			try
			{
				string? helperId = await host.StandardOutput.ReadLineAsync().WaitAsync(TimeSpan.FromSeconds(20));
				Assert.True(Int32.TryParse(helperId, out int id), "The fixture host must confirm startup.");
				helper = Process.GetProcessById(id);
				using JsonDocument report = await environment.ReadReportAsync();
				child = Process.GetProcessById(report.RootElement.GetProperty("pid").GetInt32());
				Assert.Equal(environment.Command.FileName, child.MainModule!.FileName, ignoreCase: true);
				Assert.Equal(environment.Package, report.RootElement.GetProperty("directory").GetString(), ignoreCase: true);
				Assert.Equal(environment.DataDir, report.RootElement.GetProperty("dataDir").GetString());
				Assert.Equal(CliExecutable, report.RootElement.GetProperty("cli").GetString());
				Assert.Equal("two words 工具 & literal", report.RootElement.GetProperty("argument").GetString());
				Assert.Null(ToolLaunchLease.TryAcquireMutation(environment.DataDir, ToolId));
				if (killHost)
				{
					host.Kill();
				}
				else
				{
					await host.StandardInput.WriteLineAsync("exit");
				}
				await host.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(10));
				Assert.False(child.HasExited);
				Assert.False(helper.HasExited);
				Assert.Null(ToolLaunchLease.TryAcquireMutation(environment.DataDir, ToolId));
				File.WriteAllText(environment.StopFile, "exit");
				await helper.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(15));
				Assert.Equal(37, helper.ExitCode);
				Assert.True(child.HasExited);
				using IDisposable mutation = Assert.IsAssignableFrom<IDisposable>(ToolLaunchLease.TryAcquireMutation(environment.DataDir, ToolId));
			}
			finally
			{
				await StopAsync(child);
				await StopAsync(helper);
				await StopAsync(host);
				child?.Dispose();
				helper?.Dispose();
			}
		}

		[Theory(Skip = "Requires native Windows processes.", SkipUnless = nameof(IsWindows))]
		[InlineData(false)]
		[InlineData(true)]
		public async Task StartupFailureIsReportedAndReleasesProtection(bool missingDirectory)
		{
			using LifetimeEnvironment environment = new LifetimeEnvironment();
			if (missingDirectory)
			{
				environment.Command.WorkingDirectory = Path.Combine(environment.Root, "missing-directory");
			}
			else
			{
				environment.Command.FileName = Path.Combine(environment.Package, "missing.exe");
			}
			using (ToolLaunchLease.AcquireRead(environment.DataDir, ToolId))
			{
				IOException error = await Assert.ThrowsAsync<IOException>(() => ToolLaunchBroker.StartAsync(CliExecutable, environment.DataDir, ToolId, environment.Command));
				Assert.Contains("could not start", error.Message);
			}
			await environment.AssertReleasedAsync();
			Assert.False(File.Exists(environment.ReportFile));
		}

		[Theory(Skip = "Requires native Windows processes.", SkipUnless = nameof(IsWindows))]
		[InlineData(false)]
		[InlineData(true)]
		public async Task HandoffDisconnectOnlyRetainsProtectionForAStartedChild(bool sendCommand)
		{
			using LifetimeEnvironment environment = new LifetimeEnvironment();
			string pipeName = "Toolbox.Lifetime.Test." + Guid.NewGuid().ToString("N");
			using NamedPipeServerStream pipe = new NamedPipeServerStream(pipeName, PipeDirection.InOut, 1,
				PipeTransmissionMode.Byte, PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly);
			ProcessStartInfo start = new ProcessStartInfo(CliExecutable) { UseShellExecute = false, CreateNoWindow = true };
			start.ArgumentList.Add("launch-leased");
			start.ArgumentList.Add(pipeName);
			using Process helper = Process.Start(start)!;
			Process? child = null;
			try
			{
				await pipe.WaitForConnectionAsync().WaitAsync(TimeSpan.FromSeconds(15));
				using StreamWriter writer = new StreamWriter(pipe, new UTF8Encoding(false)) { AutoFlush = true };
				using StreamReader reader = new StreamReader(pipe, Encoding.UTF8, leaveOpen: true);
				await writer.WriteLineAsync(JsonSerializer.Serialize(new[] { environment.DataDir, ToolId }));
				Assert.Equal("leased", await reader.ReadLineAsync().WaitAsync(TimeSpan.FromSeconds(10)));
				Assert.Null(ToolLaunchLease.TryAcquireMutation(environment.DataDir, ToolId));
				if (sendCommand)
				{
					// Close the pipe without waiting for startup acknowledgement, as a dying GUI can do.
					await writer.WriteLineAsync(JsonSerializer.Serialize(new
					{
						Executable = environment.Command.FileName,
						Arguments = environment.Command.ArgumentList,
						environment.Command.WorkingDirectory,
						CreateNoWindow = true,
						WindowStyle = ProcessWindowStyle.Normal,
						Environment = environment.Command.Environment,
					}));
				}
				writer.Dispose();
				pipe.Dispose();
				if (sendCommand)
				{
					using JsonDocument report = await environment.ReadReportAsync();
					child = Process.GetProcessById(report.RootElement.GetProperty("pid").GetInt32());
					Assert.False(child.HasExited);
					Assert.Null(ToolLaunchLease.TryAcquireMutation(environment.DataDir, ToolId));
					File.WriteAllText(environment.StopFile, "exit");
				}
				await helper.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(15));
				await environment.AssertReleasedAsync();
				Assert.Equal(sendCommand, File.Exists(environment.ReportFile));
			}
			finally
			{
				await StopAsync(child);
				await StopAsync(helper);
				child?.Dispose();
			}
		}

		static async Task StopAsync(Process? process)
		{
			if (process != null && !process.HasExited)
			{
				process.Kill(entireProcessTree: true);
				await process.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(10));
			}
		}

		sealed class LifetimeEnvironment : IDisposable
		{
			internal string Root { get; } = Directory.CreateTempSubdirectory("Toolbox lifetime 工具 ").FullName;
			internal string DataDir => Path.Combine(Root, "data");
			internal string Package => Path.Combine(Root, "package");
			internal string ReportFile => Path.Combine(Root, "report.json");
			internal string StopFile => Path.Combine(Root, "stop");
			internal ProcessStartInfo Command { get; }

			internal LifetimeEnvironment()
			{
				Directory.CreateDirectory(Package);
				string script = Path.Combine(Package, "tool.ps1");
				File.WriteAllText(script, """
					$ErrorActionPreference = 'Stop'
					@{ pid = $PID; directory = [Environment]::CurrentDirectory; dataDir = $env:UNREAL_TOOLBOX_DATA_DIR; cli = $env:UNREAL_TOOLBOX_CLI; argument = $args[2] } | ConvertTo-Json | Set-Content -LiteralPath ($args[0] + '.tmp') -Encoding UTF8
					Move-Item -LiteralPath ($args[0] + '.tmp') -Destination $args[0]
					$timer = [Diagnostics.Stopwatch]::StartNew()
					while (-not (Test-Path -LiteralPath $args[1])) {
					    if ($timer.Elapsed.TotalSeconds -gt 45) { exit 99 }
					    Start-Sleep -Milliseconds 20
					}
					exit 37
					""", new UTF8Encoding(true));
				Command = new ProcessStartInfo(Path.Combine(Environment.SystemDirectory, "WindowsPowerShell", "v1.0", "powershell.exe"))
				{
					UseShellExecute = false, CreateNoWindow = true, WorkingDirectory = Package,
				};
				foreach (string argument in new[] { "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", script, ReportFile, StopFile, "two words 工具 & literal" })
				{
					Command.ArgumentList.Add(argument);
				}
			}

			internal async Task<JsonDocument> ReadReportAsync()
			{
				await WaitUntilAsync(() => File.Exists(ReportFile));
				return JsonDocument.Parse(File.ReadAllText(ReportFile));
			}

			internal Task AssertReleasedAsync() => WaitUntilAsync(() =>
			{
				using IDisposable? mutation = ToolLaunchLease.TryAcquireMutation(DataDir, ToolId);
				return mutation != null;
			});

			static async Task WaitUntilAsync(Func<bool> condition)
			{
				Stopwatch timer = Stopwatch.StartNew();
				while (!condition())
				{
					Assert.True(timer.Elapsed < TimeSpan.FromSeconds(15), "Timed out waiting for the native process.");
					await Task.Delay(20);
				}
			}

			public void Dispose() => Directory.Delete(Root, recursive: true);
		}
	}
}
