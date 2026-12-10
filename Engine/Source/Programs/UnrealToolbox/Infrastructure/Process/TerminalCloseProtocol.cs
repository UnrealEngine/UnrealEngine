// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.ComponentModel;
using System.Diagnostics;
using System.Globalization;
using System.IO.Pipes;
using EpicGames.Core;

namespace UnrealToolbox
{
	/// <summary>Requests cooperative exit from the helper that owns one running terminal command.</summary>
	internal static class TerminalCloseProtocol
	{
		internal enum RequestResult
		{
			Unavailable,
			Rejected,
			Accepted,
		}

		internal static string PipeName(Process process)
			=> OperatingSystem.IsMacOS()
				? $"/tmp/utb-close-{MacProcessInfo.UserId:x8}-{process.Id:x8}-{process.StartTime.ToUniversalTime().Ticks:x16}"
				: "UnrealToolbox.Terminal.Close." + process.Id.ToString(CultureInfo.InvariantCulture) + "." + process.StartTime.ToUniversalTime().Ticks.ToString(CultureInfo.InvariantCulture);

		internal static Task<bool> TryRequestAsync(Process process, CancellationToken cancellationToken)
			=> TryRequestAsync(process, false, cancellationToken);

		internal static bool IsTerminalChild(int processId, DateTime? startedUtc)
		{
			if (processId <= 0 || startedUtc == null)
			{
				return false;
			}
			try
			{
				using Process process = Process.GetProcessById(processId);
				return !process.HasExited && process.StartTime.ToUniversalTime() == startedUtc && IsTerminalChild(process);
			}
			catch (Exception exception) when (exception is ArgumentException or InvalidOperationException or Win32Exception or NotSupportedException)
			{
				return false;
			}
		}

		static bool IsTerminalChild(Process process)
		{
			try
			{
				using Process? parent = OperatingSystem.IsMacOS()
					? MacProcessInfo.TryRead(process.Id, out MacProcessInfo information) && information.StartedUtc == process.StartTime.ToUniversalTime()
						? Process.GetProcessById(checked((int)information.ParentId)) : null
					: ProcessUtils.GetParentProcess(process);
				if (parent == null || parent.StartTime.ToUniversalTime() > process.StartTime.ToUniversalTime())
				{
					return false;
				}
				string image = parent.ProcessName;
				return String.Equals(image, "UnrealToolbox.Cli", StringComparison.OrdinalIgnoreCase)
					|| String.Equals(image, "UnrealToolbox.TerminalCommand", StringComparison.OrdinalIgnoreCase);
			}
			catch (Exception exception) when (exception is ArgumentException or InvalidOperationException or Win32Exception or NotSupportedException)
			{
				return false;
			}
		}

		internal static async Task<bool> TryRequestAsync(Process process, bool interrupt, CancellationToken cancellationToken)
			=> await TryRequestWithResultAsync(process, interrupt, cancellationToken).ConfigureAwait(false) == RequestResult.Accepted;

		internal static async Task<RequestResult> TryRequestWithResultAsync(Process process, bool interrupt, CancellationToken cancellationToken)
		{
			if (!OperatingSystem.IsWindows() && !OperatingSystem.IsMacOS())
			{
				return RequestResult.Unavailable;
			}
			using CancellationTokenSource request = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
			bool sent = false;
			try
			{
				cancellationToken.ThrowIfCancellationRequested();
				if (process.HasExited)
				{
					return RequestResult.Unavailable;
				}
				using NamedPipeClientStream pipe = new NamedPipeClientStream(".", PipeName(process), PipeDirection.InOut, PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly);
				int connectionTimeout = IsTerminalChild(process) ? 1500 : process.MainWindowHandle == IntPtr.Zero ? 500 : 0;
				request.CancelAfter(TimeSpan.FromMilliseconds(Math.Max(500, connectionTimeout)));
				await pipe.ConnectAsync(connectionTimeout, request.Token).ConfigureAwait(false);
				request.CancelAfter(TimeSpan.FromMilliseconds(500));
				await pipe.WriteAsync(new byte[] { interrupt ? (byte)2 : (byte)1 }, request.Token).ConfigureAwait(false);
				sent = true;
				byte[] response = new byte[1];
				int received = await pipe.ReadAsync(response, request.Token).ConfigureAwait(false);
				// EOF also loses the acknowledgement after a delivered request.
				return received == 0 || response[0] == 1 ? RequestResult.Accepted : RequestResult.Rejected;
			}
			catch (OperationCanceledException) when (!cancellationToken.IsCancellationRequested)
			{
				// A delivered request retains its exit grace even if the acknowledgement is lost.
				return sent ? RequestResult.Accepted : RequestResult.Unavailable;
			}
			catch (IOException)
			{
				return sent ? RequestResult.Accepted : RequestResult.Unavailable;
			}
			catch (TimeoutException)
			{
				return RequestResult.Unavailable;
			}
			catch (UnauthorizedAccessException)
			{
				// CurrentUserOnly refuses a pipe that another user's helper owns.
				return RequestResult.Unavailable;
			}
			catch (Exception exception) when (exception is InvalidOperationException or Win32Exception or NotSupportedException)
			{
				return RequestResult.Unavailable;
			}
		}

		internal static Task ListenAsync(Process child, Func<CancellationToken, Task<bool>> requestClose, CancellationToken cancellationToken)
			=> ListenAsync(child, (interrupt, token) => interrupt ? Task.FromResult(false) : requestClose(token), cancellationToken);

		internal static async Task ListenAsync(Process child, Func<bool, CancellationToken, Task<bool>> requestClose, CancellationToken cancellationToken)
		{
			string name = PipeName(child);
			while (!child.HasExited)
			{
				using NamedPipeServerStream pipe = new NamedPipeServerStream(name, PipeDirection.InOut, 1, PipeTransmissionMode.Byte, PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly);
				try
				{
					await pipe.WaitForConnectionAsync(cancellationToken).ConfigureAwait(false);
					using CancellationTokenSource request = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
					request.CancelAfter(TimeSpan.FromSeconds(1));
					byte[] message = new byte[1];
					bool accepted = await pipe.ReadAsync(message, request.Token).ConfigureAwait(false) == 1 && message[0] is 1 or 2 && !child.HasExited;
					if (accepted)
					{
						try
						{
							accepted = await requestClose(message[0] == 2, request.Token).ConfigureAwait(false);
						}
						catch (Win32Exception exception)
						{
							await Console.Error.WriteLineAsync($"Toolbox could not send the Close shortcut (system error {exception.NativeErrorCode}). Try Close again.").ConfigureAwait(false);
							accepted = false;
						}
					}
					await pipe.WriteAsync(new byte[] { accepted ? (byte)1 : (byte)0 }, request.Token).ConfigureAwait(false);
				}
				catch (OperationCanceledException) when (!cancellationToken.IsCancellationRequested)
				{
					// An incomplete client request must not hold the session's close endpoint.
				}
				catch (IOException)
				{
					// A client can leave before the acknowledgement. Process exit is verified separately.
				}
			}
		}
	}
}
