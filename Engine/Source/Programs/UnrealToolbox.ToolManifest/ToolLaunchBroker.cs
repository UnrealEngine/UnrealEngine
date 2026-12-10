// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.ComponentModel;
using System.Diagnostics;
using System.IO.Pipes;
using System.Text;
using System.Text.Json;

namespace UnrealToolbox
{
	/// <summary>Transfers a GUI launch to the bundled CLI without a gap in package protection.</summary>
	public static class ToolLaunchBroker
	{
		sealed record Request(string Executable, string[] Arguments, string WorkingDirectory,
			bool CreateNoWindow, ProcessWindowStyle WindowStyle, Dictionary<string, string?> Environment);

		/// <summary>Returns the independent helper only after it has locked the tool and started the child.</summary>
		/// <remarks>The caller must hold a read lease while validating the deployment and calling this method.</remarks>
		public static async Task<Process> StartAsync(string cli, string dataDir, string toolId, ProcessStartInfo command)
		{
			string pipeName = "UnrealToolbox.Launch." + Guid.NewGuid().ToString("N");
			using NamedPipeServerStream pipe = new NamedPipeServerStream(pipeName, PipeDirection.InOut, 1,
				PipeTransmissionMode.Byte, PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly);
			ProcessStartInfo helperInfo = new ProcessStartInfo(cli) { UseShellExecute = false, CreateNoWindow = true };
			helperInfo.ArgumentList.Add("launch-leased");
			helperInfo.ArgumentList.Add(pipeName);
			Process helper = Process.Start(helperInfo) ?? throw new IOException("The managed launch helper did not start.");
			try
			{
				using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(30));
				// An invalid or incompatible helper must fail promptly, even if it never connects.
				Task connected = pipe.WaitForConnectionAsync(timeout.Token);
				if (await Task.WhenAny(connected, helper.WaitForExitAsync(timeout.Token)).ConfigureAwait(false) != connected)
				{
					throw new IOException("The managed launch helper exited before connecting.");
				}
				await connected.ConfigureAwait(false);
				using StreamWriter writer = new StreamWriter(pipe, new UTF8Encoding(false), leaveOpen: true) { AutoFlush = true };
				using StreamReader reader = new StreamReader(pipe, Encoding.UTF8, leaveOpen: true);
				// Do not send a runnable command until the helper owns its lease. Host death before
				// this acknowledgement can then only abandon a request, never start an unprotected child.
				await writer.WriteLineAsync(JsonSerializer.Serialize(new[] { dataDir, toolId }).AsMemory(), timeout.Token).ConfigureAwait(false);
				if (await reader.ReadLineAsync(timeout.Token).ConfigureAwait(false) != "leased")
				{
					throw new IOException("The managed launch helper could not protect the tool package.");
				}
				Request request = new Request(command.FileName, command.ArgumentList.ToArray(), command.WorkingDirectory,
					command.CreateNoWindow, command.WindowStyle, new Dictionary<string, string?>(command.Environment));
				await writer.WriteLineAsync(JsonSerializer.Serialize(request).AsMemory(), timeout.Token).ConfigureAwait(false);
				// Once submitted, observe the actual OS start result. A slow start is not a failed launch.
				timeout.CancelAfter(Timeout.InfiniteTimeSpan);
				string? response = await reader.ReadLineAsync().ConfigureAwait(false);
				if (response != "started")
				{
					throw new IOException(response ?? "The managed launch helper disconnected before confirming startup.");
				}
				return helper;
			}
			catch
			{
				// Never kill the helper here. It may already own a live child when the host disconnects.
				helper.Dispose();
				throw;
			}
		}

		/// <summary>Private CLI entry point. Holds the package lease independently of the GUI lifetime.</summary>
		public static async Task<int> RunAsync(string pipeName)
		{
			using NamedPipeClientStream pipe = new NamedPipeClientStream(".", pipeName, PipeDirection.InOut,
				PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly);
			using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(30));
			await pipe.ConnectAsync(timeout.Token).ConfigureAwait(false);
			using StreamReader reader = new StreamReader(pipe, Encoding.UTF8, leaveOpen: true);
			using StreamWriter writer = new StreamWriter(pipe, new UTF8Encoding(false), leaveOpen: true) { AutoFlush = true };
			string? line = await reader.ReadLineAsync(timeout.Token).ConfigureAwait(false);
			if (line == null)
			{
				return 1;
			}
			string[] identity = JsonSerializer.Deserialize<string[]>(line) ?? throw new IOException("Missing managed launch identity.");
			if (identity.Length != 2)
			{
				throw new IOException("Invalid managed launch identity.");
			}
			using IDisposable lease = ToolLaunchLease.AcquireRead(identity[0], identity[1]);
			await writer.WriteLineAsync("leased".AsMemory(), timeout.Token).ConfigureAwait(false);
			line = await reader.ReadLineAsync(timeout.Token).ConfigureAwait(false);
			if (line == null)
			{
				return 1;
			}
			Request request = JsonSerializer.Deserialize<Request>(line) ?? throw new IOException("Missing managed launch request.");
			timeout.CancelAfter(Timeout.InfiniteTimeSpan);
			Process child;
			try
			{
				ProcessStartInfo startInfo = new ProcessStartInfo(request.Executable)
				{
					UseShellExecute = false,
					WorkingDirectory = request.WorkingDirectory,
					CreateNoWindow = request.CreateNoWindow,
					WindowStyle = request.WindowStyle,
				};
				foreach (string argument in request.Arguments)
				{
					startInfo.ArgumentList.Add(argument);
				}
				startInfo.Environment.Clear();
				foreach ((string name, string? value) in request.Environment)
				{
					startInfo.Environment[name] = value;
				}
				child = Process.Start(startInfo) ?? throw new IOException("The managed tool did not start.");
			}
			catch (Exception exception) when (exception is Win32Exception or IOException or InvalidOperationException or ArgumentException)
			{
				await writer.WriteLineAsync("The tool could not start. Check its executable and working directory.").ConfigureAwait(false);
				return 1;
			}
			using (child)
			{
				try
				{
					await writer.WriteLineAsync("started").ConfigureAwait(false);
				}
				finally
				{
					// A disconnected or exiting GUI must not release the lease of an already started child.
					await child.WaitForExitAsync().ConfigureAwait(false);
				}
				return child.ExitCode;
			}
		}
	}
}
