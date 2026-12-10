// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.IO.Pipes;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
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
		[DllImport("kernel32.dll", EntryPoint = "BeginUpdateResourceW", CharSet = CharSet.Unicode, SetLastError = true)]
		static extern IntPtr BeginUpdateResource(string path, [MarshalAs(UnmanagedType.Bool)] bool deleteExistingResources);
		[DllImport("kernel32.dll", EntryPoint = "UpdateResourceW", SetLastError = true)]
		[return: MarshalAs(UnmanagedType.Bool)]
		static extern bool UpdateResource(IntPtr update, IntPtr type, IntPtr name, ushort language, IntPtr data, uint length);

		[DllImport("kernel32.dll", EntryPoint = "EndUpdateResourceW", SetLastError = true)]
		[return: MarshalAs(UnmanagedType.Bool)]
		static extern bool EndUpdateResource(IntPtr update, [MarshalAs(UnmanagedType.Bool)] bool discard);

		static readonly string[] s_codexEnvironmentNames = { "CODEX_MANAGED_BY_NPM", "CODEX_MANAGED_BY_BUN", "CODEX_MANAGED_BY_PNPM", "CODEX_MANAGED_BY_VITE_PLUS", "CODEX_MANAGED_PACKAGE_ROOT" };
		readonly ITestOutputHelper _output;

		public TerminalIntegrationTests(ITestOutputHelper output) => _output = output;

		internal static void RequireIntegrationEnvironment()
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
			Assert.Equal(Path.GetFullPath(session.Directory), observed.WorkingDirectory);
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

		[Theory]
		[InlineData("", "a,b", new string[] { "a,b" })]
		[InlineData("", "--flag=x,y 'two words' 'trailing\\'", new string[] { "--flag=x,y", "two words", "trailing\\" })]
		[InlineData("$toolboxValues = @('a','b'); ", "$toolboxValues", new string[] { "a", "b" })]
		[InlineData("$toolboxValues = @('a','b'); ", "@toolboxValues c,d", new string[] { "a", "b", "c,d" })]
		[InlineData("$toolboxValues = @('a','b'); ", "c,d @toolboxValues", new string[] { "c,d", "a", "b" })]
		[InlineData("$toolboxValues = @('a','b'); ", "@toolboxValues @toolboxValues c,d", new string[] { "a", "b", "a", "b", "c,d" })]
		[InlineData("$toolboxValues = @(); ", "@toolboxValues c,d", new string[] { "c,d" })]
		[InlineData("$toolboxLeft = 'a'; $toolboxRight = 'b'; ", "$toolboxLeft,$toolboxRight", new string[] { "a,b" })]
		[InlineData("", "'雪' '$(throw ''injected'')' '--toolbox-foreground-owner'", new string[] { "雪", "$(throw 'injected')", "--toolbox-foreground-owner" })]
		[InlineData("", "--% a,b \"literal & word\"", new string[] { "a,b", "literal & word" })]
		[InlineData("", "`\r  a,b", new string[] { "a,b" })]
		[InlineData("function global:ToolboxNativeCaller { $toolboxValues = @('a','b'); ", "@toolboxValues c,d }; ToolboxNativeCaller", new string[] { "a", "b", "c,d" })]
		[InlineData("$toolboxValues = @('a','b'); function global:ToolboxNativeCaller { ", "@toolboxValues c,d }; ToolboxNativeCaller", new string[] { "a", "b", "c,d" })]
		[InlineData("$global:toolboxValues = @('a','b'); function global:ToolboxNativeCaller { ", "@global:toolboxValues c,d }; ToolboxNativeCaller", new string[] { "a", "b", "c,d" })]
		[InlineData("$toolboxValues = $null; ", "@toolboxValues c,d", new string[] { "c,d" })]
		[InlineData("$toolboxValues = @{foo='bar'}; ", "@toolboxValues c,d", new string[] { "-foo:bar", "c,d" })]
		[InlineData("$toolboxValues = @{foo=@('a','b')}; ", "@toolboxValues c,d", new string[] { "-foo:a", "b", "c,d" })]
		[InlineData("$toolboxValues = @{foo=$null}; ", "@toolboxValues c,d", new string[] { "-foo:", "c,d" })]
		[InlineData("$toolboxValues = @{foo=$true}; ", "@toolboxValues c,d", new string[] { "-foo:True", "c,d" })]
		[InlineData("$toolboxValues = @{foo='two words'}; ", "@toolboxValues c,d", new string[] { "-foo:two words", "c,d" })]
		[InlineData("$toolboxOptions = @{foo='bar'}; $toolboxValues = @('a','b'); ", "@toolboxOptions @toolboxValues c,d", new string[] { "-foo:bar", "a", "b", "c,d" })]
		[InlineData("function global:ToolboxNativeCaller { $toolboxOptions = @{foo='bar'}; $toolboxValues = @('a','b'); ", "@toolboxOptions @toolboxValues c,d }; ToolboxNativeCaller", new string[] { "-foo:bar", "a", "b", "c,d" })]
		[InlineData("$toolboxOptions = @{foo='bar'}; $toolboxValues = @('a','b'); function global:ToolboxNativeCaller { ", "@toolboxOptions @toolboxValues c,d }; ToolboxNativeCaller", new string[] { "-foo:bar", "a", "b", "c,d" })]
		[InlineData("", "a,b", new string[] { "a,b" }, "Invoke-ToolboxTerminalCommand.exe")]
		public async Task RetainedForegroundWrapperPreservesNativeArgumentsAndExitCodeAsync(string setup, string arguments, string[] expected, string? recorderName = null)
		{
			RequireIntegrationEnvironment();
			await using ConsoleSession session = new ConsoleSession(_output, "retained-argument-binding", recorderName);
			string initialRecord = Path.Combine(session.Directory, "initial.bin");
			ParentLaunch launch = await session.StartAsync("desktop", session.Recorder, session.Directory, new[] { "--record", initialRecord });
			await session.ReadObservationAsync(initialRecord);
			await session.DetachParentAsync(launch);
			await session.WaitForPromptAsync(launch.Helper);
			string retainedRecord = Path.Combine(session.Directory, "retained.bin");
			await session.ControlAsync(launch.Helper, "input", setup + "& '" + Path.GetFileNameWithoutExtension(session.Recorder).Replace("'", "''", StringComparison.Ordinal)
				+ "' --record '" + retainedRecord.Replace("'", "''", StringComparison.Ordinal) + "' " + arguments + "\r");
			NativeObservation retained = await session.ReadObservationAsync(retainedRecord);
			Assert.Equal(new[] { "--record", retainedRecord }.Concat(expected), retained.Arguments);
			Assert.NotEqual(0UL, retained.ConsoleWindow);
			await session.WaitForRetainedCommandsAsync();
			string exitCode = Path.Combine(session.Directory, "exit-code");
			string quotedExitCode = exitCode.Replace("'", "''", StringComparison.Ordinal);
			await session.ControlAsync(launch.Helper, "input", "[IO.File]::WriteAllText('" + quotedExitCode + ".writing',[string]$LASTEXITCODE); [IO.File]::Move('" + quotedExitCode + ".writing','" + quotedExitCode + "')\r");
			await session.WaitForFileAsync(exitCode);
			await session.FinishAsync(launch.Helper, "retained-arguments", 7);
			Assert.Equal("7", await File.ReadAllTextAsync(exitCode, TestContext.Current.CancellationToken));
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task PromptInputQueuedAfterChildExitSurvivesConsoleRestorationAsync(bool dirtyInput)
		{
			RequireIntegrationEnvironment();
			await using ConsoleSession session = new ConsoleSession(_output, "queued-prompt-input");
			string record = Path.Combine(session.Directory, "child.bin");
			ParentLaunch launch = await session.StartAsync("desktop", session.Recorder, session.Directory,
				new[] { "--record", record, "--interrupt", dirtyInput ? "--dirty-terminal" : "" });
			NativeObservation observation = await session.ReadObservationAsync(record);
			await session.DetachParentAsync(launch);
			using Process child = Process.GetProcessById(observation.ProcessId);
			string pipeName = TerminalCloseProtocol.PipeName(child);
			await session.WaitForCloseListenerAsync(pipeName, true);
			string release = Path.Combine(session.Directory, "release-controller");
			Task interrupt = session.ControlAsync(launch.Helper, "interrupt-hold", release);
			string marker = Path.Combine(session.Directory, "queued-command");
			string quotedMarker = marker.Replace("'", "''", StringComparison.Ordinal);
			try
			{
				await ConsoleSession.WaitForExitAsync(child);
				// The helper closes its listener after capturing input and before waiting for console ownership.
				await session.WaitForCloseListenerAsync(pipeName, false);
				await session.ControlAsync(launch.Helper, "input", "[IO.File]::WriteAllText('" + quotedMarker + ".writing','kept'); [IO.File]::Move('" + quotedMarker + ".writing','" + quotedMarker + "')");
			}
			finally
			{
				File.WriteAllText(release, "release");
				await interrupt;
			}
			await session.WaitForPromptAsync(launch.Helper);
			await session.ControlAsync(launch.Helper, "prompt-mode");
			// Raw console mode removes the controller's synthetic Enter key code.
			await session.ControlAsync(launch.Helper, "input", "\r");
			try
			{
				await session.WaitForFileAsync(marker);
			}
			catch
			{
				_output.WriteLine(await session.CaptureAsync(launch.Helper));
				throw;
			}
			Assert.Equal("kept", await File.ReadAllTextAsync(marker, TestContext.Current.CancellationToken));
			await session.FinishAsync(launch.Helper, "queued-prompt-input", 130);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		[InlineData(false, true)]
		[InlineData(true, true)]
		public async Task ConsumedConsoleInputDoesNotBlockPromptHandoffAsync(bool queueCommand, bool partialConsumption = false)
		{
			RequireIntegrationEnvironment();
			await using ConsoleSession session = new ConsoleSession(_output, "consumed-console-input");
			string record = Path.Combine(session.Directory, "child.bin");
			ParentLaunch launch = await session.StartAsync("desktop", session.Recorder, session.Directory,
				new[] { "--record", record, "--interrupt", "--dirty-terminal" });
			NativeObservation observation = await session.ReadObservationAsync(record);
			await session.DetachParentAsync(launch);
			using Process child = Process.GetProcessById(observation.ProcessId);
			string pipeName = TerminalCloseProtocol.PipeName(child);
			await session.WaitForCloseListenerAsync(pipeName, true);
			string marker = Path.Combine(session.Directory, "preserved");
			string quotedMarker = marker.Replace("'", "''", StringComparison.Ordinal);
			string command = "[IO.File]::WriteAllText('" + quotedMarker + ".writing','kept'); [IO.File]::Move('" + quotedMarker + ".writing','" + quotedMarker + "')";
			string release = Path.Combine(session.Directory, "release-controller");
			Task interrupt = session.ControlAsync(launch.Helper, "interrupt-hold", release);
			try
			{
				await ConsoleSession.WaitForExitAsync(child);
				await session.WaitForCloseListenerAsync(pipeName, false);
				await session.ControlAsync(launch.Helper, "drain", partialConsumption ? "partial" : "all", queueCommand ? command : String.Empty);
			}
			finally
			{
				File.WriteAllText(release, "release");
				await interrupt;
			}
			if (queueCommand)
			{
				await session.WaitForPromptAsync(launch.Helper);
				await session.ControlAsync(launch.Helper, "prompt-mode");
				await session.ControlAsync(launch.Helper, "input", "\r");
				await session.WaitForFileAsync(marker);
				Assert.Equal("kept", await File.ReadAllTextAsync(marker, TestContext.Current.CancellationToken));
			}
			await session.FinishAsync(launch.Helper, "consumed-input", 130);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		[InlineData(true, true)]
		[InlineData(true, false, "NODE.EXE")]
		public async Task RetainedPromptWaitsForOwnedConsoleChildrenBeforeRestoringInputAsync(bool descendantQueuesInput, bool grandchild = false, string? nodeName = null)
		{
			RequireIntegrationEnvironment();
			await using ConsoleSession session = new ConsoleSession(_output, "retained-console-child", nodeName);
			string initial = Path.Combine(session.Directory, "initial.bin");
			string script = Path.Combine(session.Directory, "selected.js");
			if (nodeName != null)
			{
				File.WriteAllText(script, String.Empty);
			}
			ParentLaunch launch = await session.StartAsync("desktop", session.Recorder, session.Directory,
				nodeName == null ? new[] { "--record", initial } : new[] { script, "--record", initial });
			await session.ReadObservationAsync(initial);
			await session.DetachParentAsync(launch);
			await session.WaitForPromptAsync(launch.Helper);
			string record = Path.Combine(session.Directory, "retained.bin");
			string descendantRecord = Path.Combine(session.Directory, "descendant.bin");
			string returned = Path.Combine(session.Directory, "returned");
			await session.ControlAsync(launch.Helper, "input", "& '" + Path.GetFileNameWithoutExtension(session.Recorder).Replace("'", "''", StringComparison.Ordinal)
				+ (nodeName == null ? "'" : "' '" + script.Replace("'", "''", StringComparison.Ordinal) + "'")
				+ " --record '" + record.Replace("'", "''", StringComparison.Ordinal) + "' --spawn-console-child '" + descendantRecord.Replace("'", "''", StringComparison.Ordinal)
				+ (descendantQueuesInput ? "' --child-queues-input" : "'")
				+ (grandchild ? " --child-spawns-console-child" : "")
				+ "; [IO.File]::WriteAllText('" + returned.Replace("'", "''", StringComparison.Ordinal) + "','returned')\r");
			string finalRecord = grandchild ? descendantRecord + ".grandchild" : descendantRecord;
			Process child;
			try
			{
				NativeObservation descendant = await session.ReadObservationAsync(finalRecord);
				await Task.Delay(100, TestContext.Current.CancellationToken);
				Assert.False(File.Exists(returned), "PowerShell must not return while its owned console child remains blocked.");
				child = Process.GetProcessById(descendant.ProcessId);
			}
			finally
			{
				File.WriteAllText(finalRecord + ".release", "release");
			}
			using Process ownedChild = child;
			await session.WaitForFileAsync(returned);
			Assert.True(ownedChild.HasExited, "PowerShell must wait while an owned child still uses its console.");
			await session.ControlAsync(launch.Helper, "prompt-mode");
			await session.FinishAsync(launch.Helper, "console-child", 7);
		}

		[Fact]
		public async Task SharedRetainedCommandReturnsWithoutWaitingForOtherConsoleMembersAsync()
		{
			RequireIntegrationEnvironment();
			await using ConsoleSession session = new ConsoleSession(_output, "shared-retained-console");
			string initial = Path.Combine(session.Directory, "initial.bin");
			ParentLaunch launch = await session.StartAsync("desktop", session.Recorder, session.Directory, new[] { "--record", initial });
			await session.ReadObservationAsync(initial);
			await session.DetachParentAsync(launch);
			await session.WaitForPromptAsync(launch.Helper);
			string release = Path.Combine(session.Directory, "release-member");
			Task member = session.ControlAsync(launch.Helper, "hold", release);
			try
			{
				await session.WaitForFileAsync(release + ".ready");
				string record = Path.Combine(session.Directory, "retained.bin");
				string returned = Path.Combine(session.Directory, "returned");
				await session.ControlAsync(launch.Helper, "input", "& '" + Path.GetFileNameWithoutExtension(session.Recorder).Replace("'", "''", StringComparison.Ordinal)
					+ "' --record '" + record.Replace("'", "''", StringComparison.Ordinal) + "'; [IO.File]::WriteAllText('" + returned.Replace("'", "''", StringComparison.Ordinal) + "','returned')\r");
				await session.ReadObservationAsync(record);
				await session.WaitForFileAsync(returned);
				Assert.False(member.IsCompleted, "The retained command must return while the other console member remains attached.");
			}
			finally
			{
				File.WriteAllText(release, "release");
				await member;
			}
			await session.FinishAsync(launch.Helper, "shared-retained-console", 7);
		}

		[Theory]
		[InlineData("ctrl-d")]
		[InlineData("escape-then-ctrl-d")]
		[InlineData("ctrl-d-then-ctrl-c")]
		[InlineData("ctrl-c")]
		public async Task RetainedPipelineDoesNotAcknowledgeConsoleEofAsDeliveredInputAsync(string closeKey)
		{
			RequireIntegrationEnvironment();
			await using ConsoleSession session = new ConsoleSession(_output, "retained-pipeline-close");
			string initial = Path.Combine(session.Directory, "initial.bin");
			TerminalLaunchCommand command = new TerminalLaunchCommand(session.Recorder, session.Directory, new[] { "--record", initial }) { CloseKey = closeKey };
			ParentLaunch launch = await session.StartHandoffAsync("desktop", command.ToHelperArguments());
			await session.ReadObservationAsync(initial);
			await session.DetachParentAsync(launch);
			await session.WaitForPromptAsync(launch.Helper);
			string record = Path.Combine(session.Directory, "pipeline.bin");
			string release = Path.Combine(session.Directory, "release-pipeline");
			string returned = Path.Combine(session.Directory, "returned");
			string quotedReturned = returned.Replace("'", "''", StringComparison.Ordinal);
			await session.ControlAsync(launch.Helper, "input", "'pipeline input' | & '" + Path.GetFileNameWithoutExtension(session.Recorder).Replace("'", "''", StringComparison.Ordinal)
				+ "' --record '" + record.Replace("'", "''", StringComparison.Ordinal) + "' --pipeline-input --release '" + release.Replace("'", "''", StringComparison.Ordinal)
				+ "' "
				+ "; [IO.File]::WriteAllText('" + quotedReturned + ".writing',[string]$LASTEXITCODE); [IO.File]::Move('" + quotedReturned + ".writing','" + quotedReturned + "')\r");
			try
			{
				NativeObservation observed = await session.ReadObservationAsync(record);
				using Process child = Process.GetProcessById(observed.ProcessId);
				if (closeKey is "ctrl-d-then-ctrl-c" or "ctrl-c")
				{
					await session.ControlAsync(launch.Helper, "raw-input-mode");
				}
				using (NamedPipeClientStream readiness = new NamedPipeClientStream(".", TerminalCloseProtocol.PipeName(child), PipeDirection.InOut, PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly))
				{
					await readiness.ConnectAsync(5000, TestContext.Current.CancellationToken);
				}
				Assert.Equal(TerminalCloseProtocol.RequestResult.Rejected, await TerminalCloseProtocol.TryRequestWithResultAsync(child, false, TestContext.Current.CancellationToken));
				if (closeKey == "ctrl-d-then-ctrl-c")
				{
					Assert.Equal(TerminalCloseProtocol.RequestResult.Rejected, await TerminalCloseProtocol.TryRequestWithResultAsync(child, true, TestContext.Current.CancellationToken));
				}
				Assert.False(child.HasExited);
			}
			finally
			{
				File.WriteAllText(release, "release");
			}
			await session.WaitForFileAsync(returned);
			Assert.Equal("0", await File.ReadAllTextAsync(returned, TestContext.Current.CancellationToken));
			Assert.Equal("pipeline input", (await File.ReadAllTextAsync(record + ".stdin", TestContext.Current.CancellationToken)).Trim());
			await session.FinishAsync(launch.Helper, "pipeline-close", 7);
		}

		[Fact]
		public async Task TerminalChildCanCloseAfterItsEndpointStartsLateAsync()
		{
			RequireIntegrationEnvironment();
			await using ConsoleSession session = new ConsoleSession(_output, "late-terminal-endpoint", "UnrealToolbox.TerminalCommand.exe");
			string record = Path.Combine(session.Directory, "parent.bin");
			string childRecord = Path.Combine(session.Directory, "child.bin");
			string parentRelease = Path.Combine(session.Directory, "release-parent");
			ParentLaunch launch = await session.StartAsync("desktop", session.Recorder, session.Directory,
				new[] { "--record", record, "--spawn-console-child", childRecord, "--child-queues-input", "--release", parentRelease });
			NativeObservation observed = await session.ReadObservationAsync(childRecord);
			using Process child = Process.GetProcessById(observed.ProcessId);
			await session.DetachParentAsync(launch);
			using CancellationTokenSource listener = new CancellationTokenSource();
			Task server = Task.CompletedTask;
			try
			{
				using ToolCloseProcesses processes = new ToolCloseProcesses(new[] { new ToolProcessSnapshot.ProcessInfo(child.ProcessName, session.Recorder, child.Id, child.StartTime.ToUniversalTime()) });
				Task<ToolCloseResult> close = processes.CloseAsync(null, (_, _) => throw new InvalidOperationException("A delayed terminal endpoint must receive cooperative Close."),
					_ => Task.FromResult(true), Microsoft.Extensions.Logging.Abstractions.NullLogger.Instance, TimeSpan.FromSeconds(3), TestContext.Current.CancellationToken);
				await Task.Delay(750, TestContext.Current.CancellationToken);
				Assert.False(close.IsCompleted, "The terminal Close request must wait before its endpoint starts.");
				server = TerminalCloseProtocol.ListenAsync(child, _ =>
				{
					File.WriteAllText(childRecord + ".release", "release");
					return Task.FromResult(true);
				}, listener.Token);
				ToolCloseResult result = await close;
				Assert.True(result.Closed);
				Assert.True(child.HasExited);
			}
			finally
			{
				File.WriteAllText(childRecord + ".release", "release");
				File.WriteAllText(parentRelease, "release");
				listener.Cancel();
				try { await server; }
				catch (OperationCanceledException) when (listener.IsCancellationRequested) { }
			}
			await session.FinishAsync(launch.Helper, "late-terminal-endpoint", 7);
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		[InlineData(true, "file")]
		[InlineData(false, "file")]
		[InlineData(true, "extension-search")]
		[InlineData(false, "extension-search")]
		[InlineData(true, "directory")]
		[InlineData(false, "directory")]
		[InlineData(true, "extensionless")]
		[InlineData(false, "extensionless")]
		[InlineData(true, "hard-link")]
		[InlineData(false, "hard-link")]
		[InlineData(true, "vendor-file")]
		[InlineData(false, "vendor-file")]
		public async Task RenamedNodeCloseUsesTheRealImageAndSelectedEntrypointAsync(bool selectedEntrypoint, string? opaqueMain = null)
		{
			RequireIntegrationEnvironment();
			string? node = Environment.GetEnvironmentVariable("UNREAL_TOOLBOX_TEST_NODE");
			Assert.SkipUnless(node != null && File.Exists(node), "Set UNREAL_TOOLBOX_TEST_NODE to a verified Node executable.");
			await using ConsoleSession session = new ConsoleSession(_output, "renamed-real-node");
			string runtime = Path.Combine(session.Directory, "custom-runtime.exe");
			File.Copy(node!, runtime);
			if (opaqueMain == "vendor-file")
			{
				byte[] bytes = File.ReadAllBytes(runtime);
				foreach ((string original, string replacement) in new[] { ("node.exe", "acme.exe"), ("Node.js", "Acme.js") })
				{
					byte[] search = Encoding.Unicode.GetBytes(original);
					byte[] replaced = Encoding.Unicode.GetBytes(replacement);
					Assert.Equal(search.Length, replaced.Length);
					int matches = 0;
					for (int index = 0; index <= bytes.Length - search.Length; index++)
					{
						if (bytes.AsSpan(index, search.Length).SequenceEqual(search))
						{
							replaced.CopyTo(bytes, index);
							matches++;
						}
					}
					Assert.True(matches > 0, "The verified Node version metadata must contain " + original);
				}
				File.WriteAllBytes(runtime, bytes);
				Assert.Equal("acme.exe", FileVersionInfo.GetVersionInfo(runtime).OriginalFilename);
			}
			else if (opaqueMain != null)
			{
				IntPtr update = BeginUpdateResource(runtime, false);
				Assert.NotEqual(IntPtr.Zero, update);
				bool removed = UpdateResource(update, new IntPtr(16), new IntPtr(1), 1033, IntPtr.Zero, 0);
				int error = Marshal.GetLastWin32Error();
				Assert.True(EndUpdateResource(update, !removed), "The isolated Node version metadata could not be updated.");
				Assert.True(removed, "The isolated Node version metadata could not be removed. Native error " + error);
			}
			if (opaqueMain != null)
			{
				Assert.Null(TerminalLaunchCommand.ReadNodeRuntimeImage(runtime));
			}
			const string Script = """
				const fs = require('node:fs');
				const marker = process.argv[2];
				if (marker) {
				    if (!process.stdin.isTTY) process.exit(6);
				    process.stdin.setRawMode(true);
				    process.stdin.resume();
				    fs.writeFileSync(marker + '.writing', JSON.stringify({pid:process.pid}));
				    fs.renameSync(marker + '.writing', marker);
				    process.stdin.on('data', data => { if (data.includes(4)) process.exit(0); });
				    setInterval(() => { if (fs.existsSync(marker + '.release')) process.exit(0); }, 20);
				}
				""";
			string selected = opaqueMain == "directory" ? Path.Combine(Directory.CreateDirectory(Path.Combine(session.Directory, "package")).FullName, "index.js")
				: Path.Combine(session.Directory, opaqueMain == "extensionless" ? "selected" : "selected.js");
			string unrelated = Path.Combine(session.Directory, "unrelated.js");
			File.WriteAllText(selected, Script);
			File.WriteAllText(unrelated, Script);
			string initialMain = opaqueMain switch
			{
				"extension-search" => "./selected",
				"directory" => "./package",
				"extensionless" => "./selected",
				null => selected,
				_ => "./selected.js",
			};
			TerminalLaunchCommand command = new TerminalLaunchCommand(runtime, session.Directory, new[] { initialMain }) { CloseKey = "ctrl-d" };
			ParentLaunch launch = await session.StartHandoffAsync("desktop", command.ToHelperArguments());
			await session.DetachParentAsync(launch);
			await session.WaitForPromptAsync(launch.Helper);
			string marker = Path.Combine(session.Directory, "child.json");
			string retainedMain = selectedEntrypoint ? selected : unrelated;
			if (opaqueMain == "hard-link")
			{
				string alias = Path.Combine(session.Directory, "retained alias.js");
				Assert.True(ToolProcessSnapshotTests.CreateHardLink(alias, retainedMain, IntPtr.Zero));
				retainedMain = alias;
			}
			string changeDirectory = opaqueMain == null ? String.Empty
				: "Set-Location '" + Directory.CreateDirectory(Path.Combine(session.Directory, "later directory")).FullName.Replace("'", "''", StringComparison.Ordinal) + "'\r";
			await session.ControlAsync(launch.Helper, "input", changeDirectory + "& 'custom-runtime.exe' '" + retainedMain.Replace("'", "''", StringComparison.Ordinal)
				+ "' '" + marker.Replace("'", "''", StringComparison.Ordinal) + "'\r");
			await session.WaitForFileAsync(marker);
			using JsonDocument observed = JsonDocument.Parse(await File.ReadAllTextAsync(marker, TestContext.Current.CancellationToken));
			using Process child = Process.GetProcessById(observed.RootElement.GetProperty("pid").GetInt32());
			using Process host = ProcessUtils.GetParentProcess(child) ?? throw new InvalidOperationException("The Node command host is unavailable.");
			_ = child.Handle;
			_ = host.Handle;
			try
			{
				Assert.Equal("UnrealToolbox.TerminalCommand", host.ProcessName);
				if (selectedEntrypoint)
				{
					await session.WaitForCloseListenerAsync(TerminalCloseProtocol.PipeName(child), true);
				}
				Assert.Equal(selectedEntrypoint, await TerminalCloseProtocol.TryRequestAsync(child, TestContext.Current.CancellationToken));
				if (selectedEntrypoint)
				{
					await ConsoleSession.WaitForExitAsync(child);
				}
				else
				{
					Assert.False(child.HasExited);
				}
			}
			finally
			{
				File.WriteAllText(marker + ".release", "release");
			}
			await ConsoleSession.WaitForExitAsync(child);
			await ConsoleSession.WaitForExitAsync(host);
			await session.FinishAsync(launch.Helper, "renamed-real-node", 0);
		}

		[Theory]
		[InlineData("codex", false)]
		[InlineData("codex.exe", false)]
		[InlineData("codex", true)]
		public async Task RetainedCodexKeepsSelectedNpmOwnershipWithoutChangingOtherCommandsAsync(string commandName, bool removeSelected)
		{
			RequireIntegrationEnvironment();
			await using ConsoleSession session = new ConsoleSession(_output, "codex-npm-owner");
			string executable = Path.Combine(session.Directory, "codex.exe");
			File.Copy(session.Recorder, executable);
			string package = Path.Combine(session.Directory, "selected npm '雪' $(not-code)");
			Dictionary<string, string?> inherited = new Dictionary<string, string?>
			{
				["CODEX_MANAGED_BY_NPM"] = "parent-npm",
				["CODEX_MANAGED_BY_BUN"] = "parent-bun",
				["CODEX_MANAGED_BY_PNPM"] = "parent-pnpm",
				["CODEX_MANAGED_BY_VITE_PLUS"] = "parent-vite",
				["CODEX_MANAGED_PACKAGE_ROOT"] = Path.Combine(session.Directory, "parent-package"),
			};
			string initialRecord = Path.Combine(session.Directory, "initial.bin");
			TerminalLaunchCommand command = new TerminalLaunchCommand(executable, session.Directory, new[] { "--record", initialRecord }) { CodexNpmPackageRoot = package };
			string fallbackDirectory = System.IO.Directory.CreateDirectory(Path.Combine(session.Directory, "fallback-path")).FullName;
			File.Copy(session.Recorder, Path.Combine(fallbackDirectory, "codex.exe"));
			Dictionary<string, string?> launchEnvironment = new Dictionary<string, string?>(inherited)
			{
				["PATH"] = fallbackDirectory + Path.PathSeparator + Environment.GetEnvironmentVariable("PATH"),
			};
			ParentLaunch launch = await session.StartHandoffAsync("desktop", command.ToHelperArguments(), environment: launchEnvironment);
			NativeObservation initial = await session.ReadObservationAsync(initialRecord);
			Assert.Equal(package, initial.CodexEnvironment["CODEX_MANAGED_PACKAGE_ROOT"]);
			Assert.Equal("1", initial.CodexEnvironment["CODEX_MANAGED_BY_NPM"]);
			foreach (string name in new[] { "CODEX_MANAGED_BY_BUN", "CODEX_MANAGED_BY_PNPM", "CODEX_MANAGED_BY_VITE_PLUS" })
			{
				Assert.Equal(String.Empty, initial.CodexEnvironment[name]);
			}
			await session.DetachParentAsync(launch);
			await session.WaitForPromptAsync(launch.Helper);
			if (removeSelected)
			{
				File.Delete(executable);
			}
			string retainedRecord = Path.Combine(session.Directory, "retained.bin");
			string retainedReady = Path.Combine(session.Directory, "retained-ready");
			await session.ControlAsync(launch.Helper, "input", commandName + " --record '" + retainedRecord.Replace("'", "''", StringComparison.Ordinal)
				+ "'; [IO.File]::WriteAllText('" + retainedReady.Replace("'", "''", StringComparison.Ordinal) + "','ready')\r");
			if (!removeSelected)
			{
				NativeObservation retained = await session.ReadObservationAsync(retainedRecord);
				Assert.Equal(package, retained.CodexEnvironment["CODEX_MANAGED_PACKAGE_ROOT"]);
				Assert.Equal("1", retained.CodexEnvironment["CODEX_MANAGED_BY_NPM"]);
				foreach (string name in new[] { "CODEX_MANAGED_BY_BUN", "CODEX_MANAGED_BY_PNPM", "CODEX_MANAGED_BY_VITE_PLUS" })
				{
					Assert.Equal(String.Empty, retained.CodexEnvironment[name]);
				}
			}
			await session.WaitForFileAsync(retainedReady);
			string unrelatedRecord = Path.Combine(session.Directory, "unrelated.bin");
			string unrelatedReady = Path.Combine(session.Directory, "unrelated-ready");
			await session.ControlAsync(launch.Helper, "input", "& '" + session.Recorder.Replace("'", "''", StringComparison.Ordinal) + "' --record '"
				+ unrelatedRecord.Replace("'", "''", StringComparison.Ordinal) + "'; [IO.File]::WriteAllText('"
				+ unrelatedReady.Replace("'", "''", StringComparison.Ordinal) + "','ready')\r");
			NativeObservation unrelated = await session.ReadObservationAsync(unrelatedRecord);
			await session.WaitForFileAsync(unrelatedReady);
			foreach (KeyValuePair<string, string?> value in inherited)
			{
				Assert.Equal(value.Value, unrelated.CodexEnvironment[value.Key]);
			}
			Assert.Equal(!removeSelected, File.Exists(retainedRecord));
			await session.FinishAsync(launch.Helper, "codex-owner", 7);
		}

		[Fact]
		public async Task InterruptReachesTheCommandWhenTheLaunchingProcessIgnoresCtrlCAsync()
		{
			RequireIntegrationEnvironment();
			await using ConsoleSession session = new ConsoleSession(_output, "ignored-interrupt");
			string recordFile = Path.Combine(session.Directory, "native.bin");
			// A user cannot see or change the Ctrl+C state of the process that started Toolbox, so the terminal must not depend on it.
			ParentLaunch launch = await session.StartAsync("desktop", session.Recorder, session.Directory, new[] { "--record", recordFile, "--interrupt" }, ignoreInterrupts: true);
			await session.DetachParentAsync(launch);
			await session.ReadObservationAsync(recordFile);
			await session.ControlAsync(launch.Helper, "interrupt");
			await session.FinishAsync(launch.Helper, "native", 130);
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
		[InlineData(false, false)]
		[InlineData(true, false)]
		[InlineData(false, true)]
		[InlineData(true, true)]
		public async Task FailedOrTerminatedCommandsRestoreUsablePromptInputAndScreenAsync(bool terminateChild, bool alternateScreen)
		{
			RequireIntegrationEnvironment();
			await using ConsoleSession session = new ConsoleSession(_output, "terminal-mode-reset");
			string record = Path.Combine(session.Directory, "dirty-terminal.bin");
			List<string> arguments = new List<string> { "--record", record, "--dirty-terminal" };
			if (terminateChild)
			{
				arguments.Add("--interrupt");
			}
			if (alternateScreen)
			{
				arguments.Add("--alternate-screen");
			}
			ParentLaunch launch = await session.StartAsync("desktop", session.Recorder, session.Directory, arguments);
			NativeObservation observed = await session.ReadObservationAsync(record);
			await session.DetachParentAsync(launch);
			if (terminateChild)
			{
				using Process child = Process.GetProcessById(observed.ProcessId);
				child.Kill();
				await ConsoleSession.WaitForExitAsync(child);
			}
			int expectedExitCode = terminateChild ? -1 : 1;
			await session.FinishAsync(launch.Helper, "reset-prompt", expectedExitCode);
			string text = await File.ReadAllTextAsync(Path.Combine(session.Directory, $"console-{launch.Helper.Id}.txt"), Encoding.Unicode, TestContext.Current.CancellationToken);
			Assert.DoesNotContain("terminal-events-pending", text);
			if (alternateScreen)
			{
				Assert.Contains("terminal-original-screen-marker", text, StringComparison.Ordinal);
				Assert.DoesNotContain("terminal-stale-screen-top", text, StringComparison.Ordinal);
				Assert.DoesNotContain("terminal-stale-screen-bottom", text, StringComparison.Ordinal);
			}
			else
			{
				Assert.Contains("terminal-stale-screen-bottom", text, StringComparison.Ordinal);
				Assert.True(text.IndexOf("terminal-stale-screen-bottom", StringComparison.Ordinal) < text.IndexOf($"Command exited with code {expectedExitCode}.", StringComparison.Ordinal),
					"The exit notice must follow the abandoned application screen.");
			}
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
				Assert.Equal(Path.GetFullPath(directory), observed.WorkingDirectory);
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

		[Theory]
		[InlineData(false, "ctrl-d", false, false)]
		[InlineData(true, "ctrl-d-then-ctrl-c", false, false)]
		[InlineData(false, "escape-then-ctrl-d", false, false)]
		[InlineData(false, "ctrl-c", true, false)]
		[InlineData(false, "ctrl-d", false, true)]
		[InlineData(false, "ctrl-c", true, true)]
		[InlineData(true, "ctrl-d", false, false, true)]
		public async Task RetainedCommandCanCloseCooperativelyWithoutClosingItsPowerShellAsync(bool extensionQualified, string closeKey, bool processedInput, bool redirectError, bool recorderNameHasSpaces = false)
		{
			RequireIntegrationEnvironment();
			await using ConsoleSession session = new ConsoleSession(_output, "retained-close", recorderNameHasSpaces ? "Terminal Recorder.exe" : null);
			string initialRecord = Path.Combine(session.Directory, "initial.bin");
			TerminalLaunchCommand command = new TerminalLaunchCommand(session.Recorder, session.Directory, new[] { "--record", initialRecord }) { CloseKey = closeKey };
			ParentLaunch launch = await session.StartHandoffAsync("desktop", command.ToHelperArguments());
			NativeObservation initial = await session.ReadObservationAsync(initialRecord);
			await session.DetachParentAsync(launch);
			await session.WaitForPromptAsync(launch.Helper);
			string retainedRecord = Path.Combine(session.Directory, "retained.bin");
			string commandName = extensionQualified ? Path.GetFileName(session.Recorder) : Path.GetFileNameWithoutExtension(session.Recorder);
			string completed = Path.Combine(session.Directory, "script-completed");
			string quotedCompleted = completed.Replace("'", "''", StringComparison.Ordinal);
			await session.ControlAsync(launch.Helper, "input", "& '" + commandName.Replace("'", "''", StringComparison.Ordinal) + "' --record '" + retainedRecord.Replace("'", "''", StringComparison.Ordinal)
				+ "' " + (processedInput ? "--interrupt" : "--cooperative-close --eof-only")
				+ (redirectError ? " 2>'" + Path.Combine(session.Directory, "error.txt").Replace("'", "''", StringComparison.Ordinal) + "'" : "")
				+ "; [IO.File]::WriteAllText('" + quotedCompleted + ".writing','completed'); [IO.File]::Move('" + quotedCompleted + ".writing','" + quotedCompleted + "')\r");
			NativeObservation retained = await session.ReadObservationAsync(retainedRecord);
			Assert.NotEqual(initial.ProcessId, retained.ProcessId);
			Assert.Equal(initial.ConsoleWindow, retained.ConsoleWindow);
			using Process child = Process.GetProcessById(retained.ProcessId);
			using ToolCloseTestProcess unrelated = new ToolCloseTestProcess();
			using ToolCloseProcesses processes = new ToolCloseProcesses(new[] { new ToolProcessSnapshot.ProcessInfo("TerminalRecorder", session.Recorder, child.Id, child.StartTime.ToUniversalTime()) });
			int forceRequests = 0;
			ToolCloseResult result = await processes.CloseAsync(null, (_, _) => { forceRequests++; return Task.FromResult(false); }, _ => Task.FromResult(true),
				Microsoft.Extensions.Logging.Abstractions.NullLogger.Instance, gracePeriod: TimeSpan.FromSeconds(5), cancellationToken: TestContext.Current.CancellationToken);
			Assert.True(result.Closed);
			Assert.Equal(0, forceRequests);
			Assert.False(unrelated.Process.HasExited);
			Assert.False(launch.Helper.HasExited);
			await session.WaitForFileAsync(completed);
			Assert.Equal("completed", await File.ReadAllTextAsync(completed, TestContext.Current.CancellationToken));
			await session.FinishAsync(launch.Helper, "retained-close", 7);
		}

		[Theory]
		[InlineData(437)]
		[InlineData(1252)]
		public async Task RetainedCommandRestoresItsPowerShellConsoleCodePagesAsync(int codePage)
		{
			RequireIntegrationEnvironment();
			await using ConsoleSession session = new ConsoleSession(_output, "retained-code-pages");
			string initialRecord = Path.Combine(session.Directory, "initial.bin");
			TerminalLaunchCommand command = new TerminalLaunchCommand(session.Recorder, session.Directory, new[] { "--record", initialRecord }) { CloseKey = "ctrl-d" };
			ParentLaunch launch = await session.StartHandoffAsync("desktop", command.ToHelperArguments());
			await session.ReadObservationAsync(initialRecord);
			await session.DetachParentAsync(launch);
			await session.WaitForPromptAsync(launch.Helper);
			string page = codePage.ToString(System.Globalization.CultureInfo.InvariantCulture);
			await session.ControlAsync(launch.Helper, "set-code-pages", page);
			string retainedRecord = Path.Combine(session.Directory, "retained.bin");
			await session.ControlAsync(launch.Helper, "input", "& '" + Path.GetFileName(session.Recorder).Replace("'", "''", StringComparison.Ordinal)
				+ "' --record '" + retainedRecord.Replace("'", "''", StringComparison.Ordinal) + "' --cooperative-close --eof-only\r");
			NativeObservation retained = await session.ReadObservationAsync(retainedRecord);
			using Process child = Process.GetProcessById(retained.ProcessId);
			using ToolCloseProcesses processes = new ToolCloseProcesses(new[] { new ToolProcessSnapshot.ProcessInfo("TerminalRecorder", session.Recorder, child.Id, child.StartTime.ToUniversalTime()) });
			Assert.True((await processes.CloseAsync(null, (_, _) => throw new InvalidOperationException("A cooperative command must retain its console."),
				_ => Task.FromResult(true), Microsoft.Extensions.Logging.Abstractions.NullLogger.Instance, cancellationToken: TestContext.Current.CancellationToken)).Closed);
			await session.WaitForRetainedCommandsAsync();
			await session.ControlAsync(launch.Helper, "code-pages", page);
			await session.FinishAsync(launch.Helper, "retained-code-pages", 7);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task SharedConsoleClosePreservesAnUnrelatedProcessAsync(bool approveForce)
		{
			RequireIntegrationEnvironment();
			await using ConsoleSession session = new ConsoleSession(_output, "shared-console-close");
			string initialRecord = Path.Combine(session.Directory, "initial.bin");
			TerminalLaunchCommand command = new TerminalLaunchCommand(session.Recorder, session.Directory, new[] { "--record", initialRecord });
			ParentLaunch launch = await session.StartHandoffAsync("desktop", command.ToHelperArguments());
			await session.ReadObservationAsync(initialRecord);
			await session.DetachParentAsync(launch);
			await session.WaitForPromptAsync(launch.Helper);
			string otherRecord = Path.Combine(session.Directory, "other.bin");
			string otherArguments = "--record \"" + otherRecord + "\" --interrupt";
			await session.ControlAsync(launch.Helper, "input", "Microsoft.PowerShell.Management\\Start-Process -FilePath '"
				+ session.Recorder.Replace("'", "''", StringComparison.Ordinal) + "' -ArgumentList '" + otherArguments.Replace("'", "''", StringComparison.Ordinal) + "' -NoNewWindow\r");
			NativeObservation otherObservation = await session.ReadObservationAsync(otherRecord);
			using Process other = Process.GetProcessById(otherObservation.ProcessId);
			_ = other.Handle;
			string selectedRecord = Path.Combine(session.Directory, "selected.bin");
			await session.ControlAsync(launch.Helper, "input", "& '" + Path.GetFileNameWithoutExtension(session.Recorder).Replace("'", "''", StringComparison.Ordinal)
				+ "' --record '" + selectedRecord.Replace("'", "''", StringComparison.Ordinal) + "' --interrupt\r");
			NativeObservation selectedObservation = await session.ReadObservationAsync(selectedRecord);
			using Process selected = Process.GetProcessById(selectedObservation.ProcessId);
			_ = selected.Handle;
			try
			{
				Assert.Equal(otherObservation.ConsoleWindow, selectedObservation.ConsoleWindow);
				using ToolCloseProcesses processes = new ToolCloseProcesses(new[] { new ToolProcessSnapshot.ProcessInfo("TerminalRecorder", session.Recorder, selected.Id, selected.StartTime.ToUniversalTime()) });
				int confirmations = 0;
				ToolCloseResult result = await processes.CloseAsync(null, (_, _) => { confirmations++; return Task.FromResult(approveForce); }, _ => Task.FromResult(true),
					Microsoft.Extensions.Logging.Abstractions.NullLogger.Instance, gracePeriod: TimeSpan.FromSeconds(5), cancellationToken: TestContext.Current.CancellationToken);
				Assert.Equal(approveForce, result.Closed);
				Assert.Equal(1, confirmations);
				Assert.False(other.HasExited, "Close must preserve unrelated processes in the same console.");
				Assert.Equal(approveForce, selected.HasExited);
				Assert.False(launch.Helper.HasExited);
			}
			finally
			{
				if (!selected.HasExited) { selected.Kill(); }
				if (!other.HasExited) { other.Kill(); }
				await ConsoleSession.WaitForExitAsync(selected);
				await ConsoleSession.WaitForExitAsync(other);
			}
			await session.FinishAsync(launch.Helper, "shared-close", 7);
		}

		[Fact]
		public async Task UnmanagedRetainedCallerCompletesItsOwnWorkAfterCloseAsync()
		{
			RequireIntegrationEnvironment();
			await using ConsoleSession session = new ConsoleSession(_output, "unmanaged-retained-caller");
			string initialRecord = Path.Combine(session.Directory, "initial.bin");
			TerminalLaunchCommand command = new TerminalLaunchCommand(session.Recorder, session.Directory, new[] { "--record", initialRecord }) { CloseKey = "ctrl-c" };
			ParentLaunch launch = await session.StartHandoffAsync("desktop", command.ToHelperArguments());
			await session.ReadObservationAsync(initialRecord);
			await session.DetachParentAsync(launch);
			await session.WaitForPromptAsync(launch.Helper);
			string retainedRecord = Path.Combine(session.Directory, "retained.bin");
			string stop = Path.Combine(session.Directory, "script-stop");
			string completed = Path.Combine(session.Directory, "script-completed");
			string host = Path.Combine(Path.GetDirectoryName(Environment.GetEnvironmentVariable("UNREAL_TOOLBOX_TERMINAL_HELPER"))!, "UnrealToolbox.TerminalCommand.exe");
			string script = "$child = Microsoft.PowerShell.Management\\Start-Process -FilePath '" + host.Replace("'", "''", StringComparison.Ordinal)
				+ "' -ArgumentList '--record \"" + retainedRecord.Replace("'", "''", StringComparison.Ordinal) + "\" --interrupt' -NoNewWindow -PassThru; "
				+ "while (-not [IO.File]::Exists('" + stop.Replace("'", "''", StringComparison.Ordinal) + "')) { Start-Sleep -Milliseconds 50 }; "
				+ "[IO.File]::WriteAllText('" + completed.Replace("'", "''", StringComparison.Ordinal) + "','completed'); $child.WaitForExit()";
			string encoded = Convert.ToBase64String(Encoding.Unicode.GetBytes(script));
			await session.ControlAsync(launch.Helper, "input", "& '" + Path.Combine(Environment.SystemDirectory, "WindowsPowerShell", "v1.0", "powershell.exe")
				+ "' -NoLogo -NoProfile -EncodedCommand '" + encoded + "'\r");
			NativeObservation retained = await session.ReadObservationAsync(retainedRecord);
			using Process child = Process.GetProcessById(retained.ProcessId);
			try
			{
				using ToolCloseProcesses processes = new ToolCloseProcesses(new[] { new ToolProcessSnapshot.ProcessInfo("TerminalRecorder", session.Recorder, child.Id, child.StartTime.ToUniversalTime()) });
				await processes.CloseAsync(null, (_, _) => Task.FromResult(false), _ => Task.FromResult(true),
					Microsoft.Extensions.Logging.Abstractions.NullLogger.Instance, gracePeriod: TimeSpan.FromMilliseconds(200), cancellationToken: TestContext.Current.CancellationToken);
				File.WriteAllText(stop, "stop");
				await session.WaitForFileAsync(completed);
			}
			finally
			{
				File.WriteAllText(stop, "stop");
				if (!child.HasExited)
				{
					child.Kill(entireProcessTree: true);
				}
				await ConsoleSession.WaitForExitAsync(child);
			}
			await session.FinishAsync(launch.Helper, "unmanaged-retained-caller", 7);
		}

		[Theory]
		[InlineData(false, false)]
		[InlineData(true, false)]
		[InlineData(false, true)]
		[InlineData(true, true)]
		public async Task RetainedCommandsRestoreAbandonedConsoleStateAsync(bool terminateChild, bool redirectError)
		{
			RequireIntegrationEnvironment();
			await using ConsoleSession session = new ConsoleSession(_output, "retained-console-reset");
			string initialRecord = Path.Combine(session.Directory, "initial.bin");
			TerminalLaunchCommand command = new TerminalLaunchCommand(session.Recorder, session.Directory, new[] { "--record", initialRecord });
			ParentLaunch launch = await session.StartHandoffAsync("desktop", command.ToHelperArguments());
			await session.ReadObservationAsync(initialRecord);
			await session.DetachParentAsync(launch);
			await session.WaitForPromptAsync(launch.Helper);
			string dirtyRecord = Path.Combine(session.Directory, "dirty.bin");
			string completedRecord = Path.Combine(session.Directory, "completed.bin");
			await session.ControlAsync(launch.Helper, "input", "& '" + Path.GetFileNameWithoutExtension(session.Recorder).Replace("'", "''", StringComparison.Ordinal)
				+ "' --record '" + dirtyRecord.Replace("'", "''", StringComparison.Ordinal) + "' --dirty-terminal --alternate-screen "
				+ (terminateChild ? "--interrupt" : "")
				+ (redirectError ? " 2>'" + Path.Combine(session.Directory, "error.txt").Replace("'", "''", StringComparison.Ordinal) + "'" : "")
				+ "; & '" + session.Recorder.Replace("'", "''", StringComparison.Ordinal)
				+ "' --record '" + completedRecord.Replace("'", "''", StringComparison.Ordinal) + "'\r");
			NativeObservation dirty = await session.ReadObservationAsync(dirtyRecord);
			if (terminateChild)
			{
				using Process child = Process.GetProcessById(dirty.ProcessId);
				child.Kill();
				await ConsoleSession.WaitForExitAsync(child);
			}
			await session.ReadObservationAsync(completedRecord);
			await session.FinishAsync(launch.Helper, "retained-reset", 7);
			string text = await File.ReadAllTextAsync(Path.Combine(session.Directory, $"console-{launch.Helper.Id}.txt"), Encoding.Unicode, TestContext.Current.CancellationToken);
			Assert.Contains("terminal-original-screen-marker", text, StringComparison.Ordinal);
			Assert.DoesNotContain("terminal-stale-screen-top", text, StringComparison.Ordinal);
			Assert.DoesNotContain("terminal-stale-screen-bottom", text, StringComparison.Ordinal);
			Assert.DoesNotContain("terminal-events-pending", text, StringComparison.Ordinal);
		}

		[Theory]
		[InlineData(true, false, false)]
		[InlineData(false, false, false)]
		[InlineData(true, true, false)]
		[InlineData(true, false, true)]
		[InlineData(false, false, true)]
		[InlineData(true, false, false, "NODE.EXE")]
		[InlineData(false, false, false, "NODE.EXE")]
		public async Task RetainedNodeCloseMatchesOnlyTheSelectedEntrypointAsync(bool selectedEntrypoint, bool relativeEntrypoint, bool symlinkEntrypoint, string nodeName = "node.exe")
		{
			RequireIntegrationEnvironment();
			await using ConsoleSession session = new ConsoleSession(_output, "retained-node-close");
			string executable = Path.Combine(session.Directory, nodeName);
			File.Copy(session.Recorder, executable);
			string selectedScript = Path.Combine(session.Directory, "selected.js");
			string otherScript = Path.Combine(session.Directory, "other.js");
			File.WriteAllText(selectedScript, String.Empty);
			File.WriteAllText(otherScript, String.Empty);
			string initialRecord = Path.Combine(session.Directory, "initial.bin");
			TerminalLaunchCommand command = new TerminalLaunchCommand(executable, session.Directory, new[] { selectedScript, "--record", initialRecord }) { CloseKey = "ctrl-d" };
			ParentLaunch launch = await session.StartHandoffAsync("desktop", command.ToHelperArguments());
			await session.ReadObservationAsync(initialRecord);
			await session.DetachParentAsync(launch);
			await session.WaitForPromptAsync(launch.Helper);
			string record = Path.Combine(session.Directory, "retained.bin");
			string script = selectedEntrypoint ? selectedScript : otherScript;
			if (symlinkEntrypoint)
			{
				string alias = Path.Combine(session.Directory, "entrypoint alias.js");
				bool created = false;
				try
				{
					File.CreateSymbolicLink(alias, script);
					created = true;
				}
				catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
				{
				}
				Assert.SkipUnless(created, "The current user cannot create symbolic links.");
				script = alias;
			}
			if (relativeEntrypoint)
			{
				script = ".\\" + Path.GetFileName(script);
			}
			await session.ControlAsync(launch.Helper, "input", Path.GetFileNameWithoutExtension(executable) + " '" + script.Replace("'", "''", StringComparison.Ordinal)
				+ "' --record '" + record.Replace("'", "''", StringComparison.Ordinal) + "' --cooperative-close --eof-only\r");
			NativeObservation observed = await session.ReadObservationAsync(record);
			using Process child = Process.GetProcessById(observed.ProcessId);
			if (selectedEntrypoint)
			{
				using NamedPipeClientStream readiness = new NamedPipeClientStream(".", TerminalCloseProtocol.PipeName(child), PipeDirection.InOut, PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly);
				await readiness.ConnectAsync(5000, TestContext.Current.CancellationToken);
			}
			Assert.Equal(selectedEntrypoint, await TerminalCloseProtocol.TryRequestAsync(child, TestContext.Current.CancellationToken));
			Assert.False(launch.Helper.HasExited);
			if (!selectedEntrypoint)
			{
				Assert.False(child.HasExited, "The helper must not send the selected CLI's shortcut to another Node entrypoint.");
				child.Kill();
			}
			await ConsoleSession.WaitForExitAsync(child);
			await session.FinishAsync(launch.Helper, "node-close", 7);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task ProcessedEofCloseGetsAnExitOpportunityBeforeAnInterruptAsync(bool slowClose)
		{
			RequireIntegrationEnvironment();
			await using ConsoleSession session = new ConsoleSession(_output, "processed-eof");
			string record = Path.Combine(session.Directory, "eof.bin");
			TerminalLaunchCommand command = new TerminalLaunchCommand(session.Recorder, session.Directory,
				new[] { "--record", record, "--cooperative-close", "--processed-close", "--eof-only", "--interrupt", slowClose ? "--slow-close" : "" }) { CloseKey = "ctrl-d-then-ctrl-c" };
			ParentLaunch launch = await session.StartHandoffAsync("desktop", command.ToHelperArguments());
			NativeObservation observed = await session.ReadObservationAsync(record);
			await session.DetachParentAsync(launch);
			using Process child = Process.GetProcessById(observed.ProcessId);
			_ = child.Handle;
			using ToolCloseProcesses processes = new ToolCloseProcesses(new[] { new ToolProcessSnapshot.ProcessInfo("TerminalRecorder", session.Recorder, child.Id, child.StartTime.ToUniversalTime()) });
			ToolCloseResult result = await processes.CloseAsync(null, (_, _) => Task.FromResult(false), _ => Task.FromResult(true),
				Microsoft.Extensions.Logging.Abstractions.NullLogger.Instance, gracePeriod: TimeSpan.FromSeconds(5), cancellationToken: TestContext.Current.CancellationToken);
			Assert.True(result.Closed);
			Assert.Equal(0, child.ExitCode);
			await session.FinishAsync(launch.Helper, "processed-eof", 0);
		}

		[Theory]
		[InlineData("ctrl-c", false, false)]
		[InlineData("ctrl-d", false, false)]
		[InlineData("escape-then-ctrl-d", false, false)]
		[InlineData("escape-then-ctrl-d", true, false)]
		[InlineData("ctrl-d-then-ctrl-c", false, false)]
		[InlineData("ctrl-d-then-ctrl-c", true, false)]
		[InlineData("ctrl-c", false, true)]
		[InlineData("ctrl-d-then-ctrl-c", false, true)]
		public async Task SharedCloseRequestsTheOwnedTerminalShortcutAndPreservesAnotherSessionAsync(string closeKey, bool startupDialog, bool controlEvent)
		{
			RequireIntegrationEnvironment();
			await using ConsoleSession session = new ConsoleSession(_output, "cooperative-" + closeKey);
			string record = Path.Combine(session.Directory, "owned.bin");
			List<string> arguments = new List<string> { "--record", record, controlEvent ? "--interrupt" : "--cooperative-close" };
			if (startupDialog)
			{
				arguments.Add(closeKey == "escape-then-ctrl-d" ? "--hooks-review" : "--startup-dialog");
			}
			else if (!controlEvent && closeKey != "ctrl-c")
			{
				arguments.Add("--eof-only");
			}
			TerminalLaunchCommand command = new TerminalLaunchCommand(session.Recorder, session.Directory, arguments)
			{
				Title = "Owned terminal fixture", CloseKey = closeKey,
			};
			ParentLaunch launch = await session.StartHandoffAsync("desktop", command.ToHelperArguments());
			NativeObservation observed = await session.ReadObservationAsync(record);
			await session.DetachParentAsync(launch);
			await using ConsoleSession otherSession = new ConsoleSession(_output, "preserved-" + closeKey);
			string otherRecord = Path.Combine(otherSession.Directory, "other.bin");
			ParentLaunch otherLaunch = await otherSession.StartAsync("desktop", otherSession.Recorder, otherSession.Directory, new[] { "--record", otherRecord, "--cooperative-close" });
			NativeObservation otherObserved = await otherSession.ReadObservationAsync(otherRecord);
			await otherSession.DetachParentAsync(otherLaunch);
			Assert.NotEqual(observed.ConsoleWindow, otherObserved.ConsoleWindow);
			using Process child = Process.GetProcessById(observed.ProcessId);
			using Process other = Process.GetProcessById(otherObserved.ProcessId);
			using ToolCloseProcesses processes = new ToolCloseProcesses(new[] { new ToolProcessSnapshot.ProcessInfo("TerminalRecorder", session.Recorder, child.Id, child.StartTime.ToUniversalTime()) });
			int forceRequests = 0;
			ToolCloseResult result = await processes.CloseAsync(null, (_, _) => { forceRequests++; return Task.FromResult(false); }, _ => Task.FromResult(true), Microsoft.Extensions.Logging.Abstractions.NullLogger.Instance, gracePeriod: TimeSpan.FromSeconds(5));
			Assert.True(result.Closed);
			Assert.Equal(0, forceRequests);
			Assert.True(child.HasExited);
			Assert.False(other.HasExited);
			Assert.False(await TerminalCloseProtocol.TryRequestAsync(child, TestContext.Current.CancellationToken));
			await session.FinishAsync(launch.Helper, "owned-close", controlEvent ? 130 : 0);
			using ToolCloseProcesses otherProcesses = new ToolCloseProcesses(new[] { new ToolProcessSnapshot.ProcessInfo("TerminalRecorder", otherSession.Recorder, other.Id, other.StartTime.ToUniversalTime()) });
			ToolCloseResult otherResult = await otherProcesses.CloseAsync(null, (_, _) => Task.FromResult(false), _ => Task.FromResult(true), Microsoft.Extensions.Logging.Abstractions.NullLogger.Instance, gracePeriod: TimeSpan.FromSeconds(5));
			Assert.True(otherResult.Closed);
			await otherSession.FinishAsync(otherLaunch.Helper, "other-close", 0);
		}

		[Fact]
		public async Task NativeComImageRemainsIdentifiableWhenModuleAccessIsDeniedAsync()
		{
			RequireIntegrationEnvironment();
			await using ConsoleSession session = new ConsoleSession(_output, "com-image-access");
			string executable = Path.GetFullPath(Path.Combine(session.Directory, "TerminalRecorder.com"));
			File.Copy(session.Recorder, executable);
			string record = Path.Combine(session.Directory, "native.bin");
			ParentLaunch launch = await session.StartAsync("desktop", executable, session.Directory, new[] { "--record", record, "--interrupt", "--deny-module-read" });
			NativeObservation observed = await session.ReadObservationAsync(record);
			await session.DetachParentAsync(launch);
			using Process child = Process.GetProcessById(observed.ProcessId);
			Assert.Equal(executable, EpicGames.Core.ProcessUtils.GetProcessImageName(child.Id));
			Assert.Equal(5, Assert.Throws<Win32Exception>(() => child.MainModule).NativeErrorCode);
			Assert.Equal(executable, ToolProcessSnapshot.ReadExecutablePath(child));
			ToolProcessSnapshot snapshot = new ToolProcessSnapshot();
			Assert.Equal(ToolRuntimeStatus.Running, snapshot.Read(new[] { executable }, TestContext.Current.CancellationToken)[executable]);
			using ToolCloseProcesses processes = new ToolCloseProcesses(new[] { new ToolProcessSnapshot.ProcessInfo("TerminalRecorder", executable, child.Id, child.StartTime.ToUniversalTime()) });
			ToolCloseResult result = await processes.CloseAsync(null, (_, _) => Task.FromResult(false), _ => Task.FromResult(true), Microsoft.Extensions.Logging.Abstractions.NullLogger.Instance, gracePeriod: TimeSpan.FromSeconds(5));
			Assert.True(result.Closed);
			Assert.True(child.HasExited);
			await session.FinishAsync(launch.Helper, "com-image-close", 130);
		}

		internal sealed record ParentLaunch(Process Parent, Process Helper, ulong ConsoleWindow);
		internal sealed record NativeObservation(string[] Arguments, string WorkingDirectory, ulong ConsoleWindow, int ProcessId, IReadOnlyDictionary<string, string> CodexEnvironment);

		/// <summary>Owns only this test's subprocesses and evidence. Never invokes a console API in the test host.</summary>
		internal sealed class ConsoleSession : IAsyncDisposable
		{
			static readonly TimeSpan s_timeout = TimeSpan.FromSeconds(30);
			readonly ITestOutputHelper _output;
			readonly string _helper;
			readonly string _parent;
			readonly bool _isolateRuntime;
			readonly List<Process> _owned = new List<Process>();
			readonly List<Process> _commandHosts = new List<Process>();
			readonly Dictionary<Process, Task<string>> _errors = new Dictionary<Process, Task<string>>();

			public string Directory { get; }
			public string Recorder { get; }

			public ConsoleSession(ITestOutputHelper output, string scenario, string? recorderName = null)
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
				if (recorderName != null)
				{
					string copiedRecorder = Path.Combine(Directory, recorderName);
					File.Copy(Recorder, copiedRecorder);
					Recorder = copiedRecorder;
				}
				_output.WriteLine("Native console evidence: " + Directory);
			}

			static string RequireExecutable(string? path, string setting)
			{
				Assert.True(!String.IsNullOrEmpty(path) && Path.IsPathFullyQualified(path) && File.Exists(path), "Missing executable prerequisite: " + setting);
				return path!;
			}

			public Task<ParentLaunch> StartAsync(string consoleKind, string executable, string directory, IReadOnlyList<string> arguments, bool ignoreInterrupts = false)
				=> StartHandoffAsync(consoleKind, new TerminalLaunchCommand(executable, directory, arguments).ToHelperArguments(), ignoreInterrupts);

			public async Task<ParentLaunch> StartHandoffAsync(string consoleKind, IReadOnlyList<string> arguments, bool ignoreInterrupts = false, IReadOnlyDictionary<string, string?>? environment = null)
			{
				ProcessStartInfo startInfo = StartInfo(_parent, new[] { consoleKind, _helper, Directory, _isolateRuntime ? "1" : "0", "--" }.Concat(arguments));
				if (environment != null)
				{
					foreach (KeyValuePair<string, string?> value in environment)
					{
						startInfo.Environment[value.Key] = value.Value;
					}
				}
				// Windows starts a new process group with Ctrl+C ignored. The helper inherits that state from this parent.
				startInfo.CreateNewProcessGroup = ignoreInterrupts;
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
				using BinaryReader reader = new BinaryReader(new FileStream(file, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete));
				uint count = reader.ReadUInt32();
				Assert.InRange(count, 0U, 1024U);
				string[] arguments = new string[count];
				for (int index = 0; index < arguments.Length; index++)
				{
					arguments[index] = ReadNativeString(reader);
				}
				string directory = ReadNativeString(reader);
				ulong console = reader.ReadUInt64();
				int processId = reader.ReadInt32();
				int parentId = reader.ReadInt32();
				long parentStarted = reader.ReadInt64();
				Process? host = null;
				try
				{
					host = Process.GetProcessById(parentId);
					if (host.ProcessName == "UnrealToolbox.TerminalCommand" && host.StartTime.ToUniversalTime() == DateTime.FromFileTimeUtc(parentStarted))
					{
						_ = host.Handle;
						_commandHosts.Add(host);
						_owned.Add(host);
						host = null;
					}
				}
				catch (Exception exception) when (exception is ArgumentException or InvalidOperationException or Win32Exception)
				{
					// An exited parent has no remaining command host to wait for.
				}
				finally
				{
					host?.Dispose();
				}
				Dictionary<string, string> environment = new Dictionary<string, string>();
				foreach (string name in s_codexEnvironmentNames)
				{
					environment.Add(name, ReadNativeString(reader));
				}
				return new NativeObservation(arguments, directory, console, processId, environment);
			}

			public Task WaitForFileAsync(string file)
				=> EventuallyAsync(() => Task.FromResult(File.Exists(file)), "PowerShell did not complete the retained command.");

			public Task WaitForCloseListenerAsync(string pipeName, bool present)
				=> EventuallyAsync(() => Task.FromResult(System.IO.Directory.EnumerateFiles(@"\\.\pipe\")
					.Any(path => Path.GetFileName(path) == pipeName) == present), "The terminal Close listener did not reach the expected state.");

			static string ReadNativeString(BinaryReader reader)
			{
				uint length = reader.ReadUInt32();
				Assert.InRange(length, 0U, 32768U);
				byte[] data = reader.ReadBytes(checked((int)length * 2));
				Assert.Equal((int)length * 2, data.Length);
				return Encoding.Unicode.GetString(data);
			}

			public async Task<string> WaitForPromptAsync(Process helper, string? expectedText = null)
			{
				string text = String.Empty;
				await EventuallyAsync(async () =>
				{
					text = await CaptureAsync(helper, allowPendingConsole: true);
					return text.Contains("PS ", StringComparison.Ordinal) && (expectedText == null || text.Contains(expectedText, StringComparison.Ordinal));
				}, "The helper did not retain a PowerShell prompt.");
				return text;
			}

			public async Task FinishAsync(Process helper, string name, int expectedExitCode, string? expectedText = null)
			{
				await WaitForRetainedCommandsAsync();
				string text = await WaitForPromptAsync(helper, expectedText ?? $"Command exited with code {expectedExitCode}.");
				Assert.Contains(expectedText ?? $"Command exited with code {expectedExitCode}.", text);
				await ControlAsync(helper, "prompt-mode");
				string marker = Path.Combine(Directory, name + ".prompt-ready");
				// Deliberate test input to the retained prompt, never production argv transport.
				string command = "[IO.File]::WriteAllText('" + marker.Replace("'", "''", StringComparison.Ordinal) + "','ready')\r";
				await ControlAsync(helper, "input", command);
				string? markerText = null;
				await EventuallyAsync(async () =>
				{
					if (!File.Exists(marker))
					{
						return false;
					}
					try
					{
						markerText = await File.ReadAllTextAsync(marker, TestContext.Current.CancellationToken);
						return true;
					}
					catch (IOException exception) when ((exception.HResult & 0xffff) == 32)
					{
						return false;
					}
				}, "The prompt did not execute console input.");
				Assert.Equal("ready", markerText);
				await ControlAsync(helper, "input", "exit\r");
				await WaitForExitAsync(helper);
				Assert.Equal(expectedExitCode, helper.ExitCode);
			}

			public Task WaitForRetainedCommandsAsync() => Task.WhenAll(_commandHosts.Select(WaitForExitAsync));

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
