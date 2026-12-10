// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.IO.Pipes;
using System.Security;
using System.Text.Json;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	internal sealed class ToolUpdateServer : IAsyncDisposable
	{
		const int MaximumConsecutiveListenerFailures = 5;

		readonly Func<ToolUpdateRequest, ToolUpdateResponse> _handleRequest;
		readonly ILogger<ToolUpdateServer> _logger;
		readonly Func<NamedPipeServerStream> _createPipe;
		readonly Func<CancellationToken, Task> _retryDelayAsync;
		readonly CancellationTokenSource _stopping = new CancellationTokenSource();
		Task? _serverTask;

		internal Task Completion => _serverTask ?? Task.CompletedTask;

		public ToolUpdateServer(ToolCatalog catalog, ILogger<ToolUpdateServer> logger)
			: this(request => catalog.HandleToolUpdate(request), logger, () => CreatePipe(ToolUpdateProtocol.GetPipeName()))
		{
		}

		internal ToolUpdateServer(Func<ToolUpdateRequest, ToolUpdateResponse> handleRequest, ILogger<ToolUpdateServer> logger, string pipeName)
			: this(handleRequest, logger, () => CreatePipe(pipeName))
		{
		}

		internal ToolUpdateServer(Func<ToolUpdateRequest, ToolUpdateResponse> handleRequest, ILogger<ToolUpdateServer> logger,
			Func<NamedPipeServerStream> createPipe, Func<CancellationToken, Task>? retryDelayAsync = null)
		{
			_handleRequest = handleRequest;
			_logger = logger;
			_createPipe = createPipe;
			_retryDelayAsync = retryDelayAsync ?? (cancellationToken => Task.Delay(TimeSpan.FromSeconds(1), cancellationToken));
		}

		static NamedPipeServerStream CreatePipe(string pipeName)
			=> new NamedPipeServerStream(pipeName, PipeDirection.InOut, 1,
				PipeTransmissionMode.Byte, PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly);

		internal void Start()
		{
			_serverTask ??= Task.Run(() => RunAsync(_stopping.Token));
		}

		async Task RunAsync(CancellationToken cancellationToken)
		{
			try
			{
				await RunListenerAsync(cancellationToken);
			}
			catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
			{
			}
			catch (Exception exception)
			{
				try
				{
					_logger.LogError(exception, "Tool update listener stopped unexpectedly. Restart Toolbox to restore CLI access.");
				}
				catch (Exception loggingException)
				{
					// A logging-provider failure must not hide the original listener failure.
					Trace.TraceError("Tool update listener stopped: {0}. Logging also failed: {1}", exception, loggingException);
				}
			}
		}

		async Task RunListenerAsync(CancellationToken cancellationToken)
		{
			int consecutiveFailures = 0;
			while (!cancellationToken.IsCancellationRequested)
			{
				try
				{
					using NamedPipeServerStream pipe = _createPipe();
					while (!cancellationToken.IsCancellationRequested)
					{
						await pipe.WaitForConnectionAsync(cancellationToken);
						consecutiveFailures = 0;
						await HandleClientAsync(pipe, cancellationToken);
						// Reuse the listener so a rejected client does not cause a global retry delay.
						pipe.Disconnect();
					}
				}
				catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or SecurityException)
				{
					if (++consecutiveFailures >= MaximumConsecutiveListenerFailures)
					{
						throw;
					}
					_logger.LogWarning(exception, "Tool update listener could not accept connections. Retrying after failure {FailureCount} of {FailureLimit}.",
						consecutiveFailures, MaximumConsecutiveListenerFailures);
					await _retryDelayAsync(cancellationToken);
				}
			}
		}

		async Task HandleClientAsync(NamedPipeServerStream pipe, CancellationToken cancellationToken)
		{
			using CancellationTokenSource requestTimeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
			requestTimeout.CancelAfter(TimeSpan.FromSeconds(5));
			try
			{
				ToolUpdateRequest request = await ToolUpdateProtocol.ReadAsync<ToolUpdateRequest>(pipe, requestTimeout.Token);
				ToolUpdateResponse response;
				try
				{
					response = _handleRequest(request);
				}
				catch (OperationCanceledException) when (requestTimeout.IsCancellationRequested)
				{
					throw;
				}
				catch (Exception exception)
				{
					_logger.LogWarning(exception, "Tool update request could not be accepted");
					response = new ToolUpdateResponse(false, "error", "The update could not be queued. Check Toolbox for details.");
				}
				await ToolUpdateProtocol.WriteAsync(pipe, response, requestTimeout.Token);
				// The CLI closes after reading its reply. Disconnecting sooner can discard unread data.
				// This wait shares the request deadline and does not prove acknowledgement receipt.
				if (await pipe.ReadAsync(new byte[1], requestTimeout.Token) != 0)
				{
					throw new InvalidDataException("Only one tool update request is allowed per connection.");
				}
			}
			catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
			{
				throw;
			}
			catch (OperationCanceledException) when (requestTimeout.IsCancellationRequested)
			{
				_logger.LogDebug("Tool update client timed out");
			}
			catch (Exception exception) when (exception is IOException or InvalidDataException or JsonException or UnauthorizedAccessException or SecurityException)
			{
				_logger.LogWarning(exception, "Tool update client request failed");
			}
		}

		public async ValueTask DisposeAsync()
		{
			try
			{
				await _stopping.CancelAsync();
				if (_serverTask != null)
				{
					// RunAsync reports terminal failures. Even a failed fallback logger cannot break host cleanup.
					await _serverTask.ConfigureAwait(ConfigureAwaitOptions.SuppressThrowing);
				}
			}
			finally
			{
				_stopping.Dispose();
			}
		}
	}
}
