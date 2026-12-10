// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#nullable enable

using System;
using System.IO;
using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using Log = Gauntlet.Log;

namespace UE;

/// <summary>
/// A local stand-in for the crash report upload address (DataRouterUrl). It answers every upload with 200, so a test can
/// make CrashReportClient send a report without the report reaching the crash report database.
/// </summary>
internal sealed class CrashReportClientUploadReceiver : IDisposable
{
	private const string HeaderEnd = "\r\n\r\n";
	private const string ContentLengthHeader = "Content-Length:";

	private static readonly byte[] s_continueResponse = Encoding.ASCII.GetBytes("HTTP/1.1 100 Continue\r\n\r\n");
	private static readonly byte[] s_okResponse = Encoding.ASCII.GetBytes("HTTP/1.1 200 OK\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
	private static readonly TimeSpan s_disposeTimeout = TimeSpan.FromSeconds(5);

	private readonly TcpListener _listener = new(IPAddress.Loopback, 0);
	private readonly CancellationTokenSource _cancellation = new();
	private readonly Task _acceptLoop;
	private int _uploadCount;

	/// <summary>
	/// Starts listening on a free loopback port.
	/// </summary>
	public CrashReportClientUploadReceiver()
	{
		_listener.Start();
		int port = ((IPEndPoint)_listener.LocalEndpoint).Port;
		Url = new Uri($"http://127.0.0.1:{port}/datarouter/api/v1/public/data");
		_acceptLoop = AcceptUploadsAsync(_cancellation.Token);
	}

	/// <summary>
	/// The address to give CrashReportClient as its DataRouterUrl.
	/// </summary>
	public Uri Url { get; }

	/// <summary>
	/// The number of uploads received and answered with 200.
	/// </summary>
	public int UploadCount => Volatile.Read(ref _uploadCount);

	/// <inheritdoc/>
	public void Dispose()
	{
		_cancellation.Cancel();
		_listener.Stop();
		try
		{
			_acceptLoop.Wait(s_disposeTimeout);
		}
		catch (AggregateException)
		{
			// The loop only ends with cancellation or a stopped listener; nothing to report at shutdown.
		}
		_cancellation.Dispose();
	}

	/// <summary>
	/// Accepts connections one at a time until cancelled, answering each upload with 200.
	/// </summary>
	/// <param name="cancellationToken">Stops the loop.</param>
	/// <returns>A task that completes when the loop stops.</returns>
	private async Task AcceptUploadsAsync(CancellationToken cancellationToken)
	{
		while (!cancellationToken.IsCancellationRequested)
		{
			TcpClient client;
			try
			{
				client = await _listener.AcceptTcpClientAsync(cancellationToken);
			}
			catch (OperationCanceledException)
			{
				return;
			}
			catch (Exception ex) when (ex is ObjectDisposedException || ex is SocketException)
			{
				// Dispose stopped the listener.
				return;
			}

			using (client)
			{
				try
				{
					await ReceiveUploadAsync(client.GetStream(), cancellationToken);
					int count = Interlocked.Increment(ref _uploadCount);
					Log.Info("Crash report upload {Count} received at {Url}", count, Url);
				}
				catch (OperationCanceledException)
				{
					return;
				}
				catch (IOException ex)
				{
					Log.Warning("A crash report upload to {Url} broke off: {Message}", Url, ex.Message);
				}
			}
		}
	}

	/// <summary>
	/// Reads one HTTP request with a Content-Length body and answers it with 200.
	/// </summary>
	/// <param name="stream">The connection's stream.</param>
	/// <param name="cancellationToken">Stops the read.</param>
	/// <returns>A task that completes once the answer is sent.</returns>
	/// <exception cref="IOException">The connection closed before the whole request arrived.</exception>
	private static async Task ReceiveUploadAsync(NetworkStream stream, CancellationToken cancellationToken)
	{
		MemoryStream received = new();
		byte[] buffer = new byte[64 * 1024];
		int headerLength = -1;
		while (headerLength < 0)
		{
			int read = await stream.ReadAsync(buffer, cancellationToken);
			if (read == 0)
			{
				throw new IOException("The connection closed before the request headers ended");
			}
			received.Write(buffer, 0, read);
			int headerEnd = Encoding.ASCII.GetString(received.GetBuffer(), 0, (int)received.Length).IndexOf(HeaderEnd, StringComparison.Ordinal);
			if (headerEnd >= 0)
			{
				headerLength = headerEnd + HeaderEnd.Length;
			}
		}

		string headers = Encoding.ASCII.GetString(received.GetBuffer(), 0, headerLength);
		if (headers.Contains("Expect: 100-continue", StringComparison.OrdinalIgnoreCase))
		{
			await stream.WriteAsync(s_continueResponse, cancellationToken);
		}

		long bodyRemaining = GetContentLength(headers) - (received.Length - headerLength);
		while (bodyRemaining > 0)
		{
			int read = await stream.ReadAsync(buffer, cancellationToken);
			if (read == 0)
			{
				throw new IOException($"The connection closed with {bodyRemaining} bytes of the upload missing");
			}
			bodyRemaining -= read;
		}

		await stream.WriteAsync(s_okResponse, cancellationToken);
	}

	/// <summary>
	/// Reads the Content-Length header of an HTTP request.
	/// </summary>
	/// <param name="headers">The request line and headers.</param>
	/// <returns>The body length, or 0 when the header is missing.</returns>
	private static long GetContentLength(string headers)
	{
		foreach (string line in headers.Split("\r\n"))
		{
			if (line.StartsWith(ContentLengthHeader, StringComparison.OrdinalIgnoreCase))
			{
				return Int64.Parse(line.AsSpan(ContentLengthHeader.Length).Trim(), System.Globalization.CultureInfo.InvariantCulture);
			}
		}
		return 0;
	}
}
