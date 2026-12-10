// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers.Binary;
using System.Collections.Concurrent;
using System.IO;
using System.IO.Pipes;
using System.Security;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public sealed class ToolUpdateContractTests
	{
		sealed class ListenerLogger : ILogger<ToolUpdateServer>
		{
			readonly bool _throwOnLog;
			int _warningCount;
			internal int WarningCount => Volatile.Read(ref _warningCount);
			internal readonly ConcurrentQueue<Exception> Errors = new ConcurrentQueue<Exception>();
			internal ListenerLogger(bool throwOnLog = false) => _throwOnLog = throwOnLog;
			public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
			public bool IsEnabled(LogLevel logLevel) => true;
			public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
			{
				if (logLevel == LogLevel.Warning)
				{
					Interlocked.Increment(ref _warningCount);
				}
				if (logLevel >= LogLevel.Error && exception != null)
				{
					Errors.Enqueue(exception);
				}
				if (_throwOnLog)
				{
					throw new InvalidOperationException("Injected logging provider failure.");
				}
			}
		}

		static NamedPipeServerStream CreatePipe(string pipeName)
			=> new NamedPipeServerStream(pipeName, PipeDirection.InOut, 1,
				PipeTransmissionMode.Byte, PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly);

		static ToolUpdateResponse Ready(ToolUpdateRequest request) => new ToolUpdateResponse(true, "ready", "test", request.ToolId);

		static MemoryStream Frame(string json)
		{
			byte[] payload = Encoding.UTF8.GetBytes(json);
			byte[] frame = new byte[payload.Length + 4];
			BinaryPrimitives.WriteInt32LittleEndian(frame, payload.Length);
			payload.CopyTo(frame, 4);
			return new MemoryStream(frame);
		}

		[Theory]
		[InlineData("{}")]
		[InlineData("{\"operation\":\"status\"}")]
		[InlineData("{\"operation\":null,\"toolId\":\"test\"}")]
		[InlineData("{\"operation\":\"status\",\"toolId\":null}")]
		public async Task RequestFieldsCannotSilentlyDefaultWhenMissingOrNull(string json)
		{
			using MemoryStream stream = Frame(json);
			await Assert.ThrowsAsync<JsonException>(() => ToolUpdateProtocol.ReadAsync<ToolUpdateRequest>(stream, CancellationToken.None));
		}

		[Theory]
		[InlineData("{\"ok\":true}")]
		[InlineData("{\"state\":\"ready\",\"message\":\"test\"}")]
		[InlineData("{\"ok\":true,\"state\":null,\"message\":\"test\"}")]
		[InlineData("{\"ok\":false,\"state\":\"error\",\"message\":null}")]
		public async Task ResponseFieldsCannotSilentlyDefaultWhenMissingOrNull(string json)
		{
			using MemoryStream stream = Frame(json);
			await Assert.ThrowsAsync<JsonException>(() => ToolUpdateProtocol.ReadAsync<ToolUpdateResponse>(stream, CancellationToken.None));
		}

		[Fact]
		public async Task OptionalFieldsAndAdditiveFieldsRemainCompatible()
		{
			using MemoryStream requestStream = Frame("{\"operation\":\"status\",\"toolId\":\"test\",\"futureField\":true}");
			ToolUpdateRequest request = await ToolUpdateProtocol.ReadAsync<ToolUpdateRequest>(requestStream, CancellationToken.None);
			Assert.Equal(new ToolUpdateRequest("status", "test"), request);
			using MemoryStream responseStream = Frame("{\"ok\":false,\"state\":\"error\",\"message\":\"test\",\"futureField\":true}");
			ToolUpdateResponse response = await ToolUpdateProtocol.ReadAsync<ToolUpdateResponse>(responseStream, CancellationToken.None);
			Assert.Equal(new ToolUpdateResponse(false, "error", "test"), response);
		}

		[Fact]
		public async Task StalledClientTimesOutAndDoesNotBlockTheNextClient()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Tool update commands currently require Windows.");
			string pipeName = "ToolUpdateTests." + Guid.NewGuid().ToString("N");
			int handled = 0;
			await using ToolUpdateServer server = new ToolUpdateServer(request =>
			{
				Interlocked.Increment(ref handled);
				return new ToolUpdateResponse(true, "ready", "recovered", request.ToolId);
			}, NullLogger<ToolUpdateServer>.Instance, pipeName);
			server.Start();
			using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(15));
			using (NamedPipeClientStream stalled = new NamedPipeClientStream(".", pipeName, PipeDirection.InOut, PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly))
			{
				await stalled.ConnectAsync(timeout.Token);
				Assert.Equal(0, await stalled.ReadAsync(new byte[1], timeout.Token));
			}
			Assert.True((await ToolUpdateProtocol.SendAsync(new ToolUpdateRequest("status", "test"), pipeName, timeout.Token)).Ok);
			Assert.Equal(1, handled);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task ServerShutdownDoesNotWaitForAnIdleOrIncompleteClient(bool connect)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Tool update commands currently require Windows.");
			string pipeName = "ToolUpdateTests." + Guid.NewGuid().ToString("N");
			int handled = 0;
			ToolUpdateServer server = new ToolUpdateServer(request =>
			{
				Interlocked.Increment(ref handled);
				return new ToolUpdateResponse(true, "ready", "test", request.ToolId);
			}, NullLogger<ToolUpdateServer>.Instance, pipeName);
			using NamedPipeClientStream client = new NamedPipeClientStream(".", pipeName, PipeDirection.InOut, PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly);
			try
			{
				server.Start();
				if (connect)
				{
					using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(5));
					await client.ConnectAsync(timeout.Token);
					await client.WriteAsync(new byte[] { 1 }, timeout.Token);
				}
			}
			finally
			{
				await server.DisposeAsync().AsTask().WaitAsync(TimeSpan.FromSeconds(5));
			}
			Assert.Equal(0, handled);
		}

		[Theory]
		[InlineData("io")]
		[InlineData("access")]
		[InlineData("identity")]
		public async Task RecoverableListenerFailureBacksOffBeforeAcceptingAnotherClient(string failure)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Tool update commands currently require Windows.");
			string pipeName = "ToolUpdateTests." + Guid.NewGuid().ToString("N");
			Exception exception = failure switch
			{
				"io" => new IOException("Injected listener failure."),
				"access" => new UnauthorizedAccessException("Injected listener permission failure."),
				_ => new SecurityException("Injected identity lookup failure."),
			};
			int creations = 0;
			int retries = 0;
			TaskCompletionSource retryStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource allowRetry = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			NamedPipeServerStream Create()
			{
				if (Interlocked.Increment(ref creations) == 1)
				{
					throw exception;
				}
				return CreatePipe(pipeName);
			}
			async Task DelayAsync(CancellationToken cancellationToken)
			{
				Interlocked.Increment(ref retries);
				retryStarted.TrySetResult();
				await allowRetry.Task.WaitAsync(cancellationToken);
			}
			await using ToolUpdateServer server = new ToolUpdateServer(Ready, NullLogger<ToolUpdateServer>.Instance, Create, DelayAsync);
			server.Start();
			using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(5));
			await retryStarted.Task.WaitAsync(timeout.Token);
			Assert.Equal(1, Volatile.Read(ref creations));
			Assert.False(server.Completion.IsCompleted);
			allowRetry.TrySetResult();
			Assert.True((await ToolUpdateProtocol.SendAsync(new ToolUpdateRequest("status", "test"), pipeName, timeout.Token)).Ok);
			Assert.Equal(1, Volatile.Read(ref retries));
		}

		[Theory]
		[InlineData("io")]
		[InlineData("access")]
		[InlineData("identity")]
		public async Task PersistentListenerFailureStopsAfterBoundedRetries(string failure)
		{
			Exception exception = failure switch
			{
				"io" => new IOException("Injected persistent listener failure."),
				"access" => new UnauthorizedAccessException("Injected persistent permission failure."),
				_ => new SecurityException("Injected persistent identity failure."),
			};
			int creations = 0;
			int retries = 0;
			NamedPipeServerStream FailCreate()
			{
				Interlocked.Increment(ref creations);
				throw exception;
			}
			Task DelayAsync(CancellationToken cancellationToken)
			{
				Interlocked.Increment(ref retries);
				return Task.Delay(1, cancellationToken);
			}
			ListenerLogger logger = new ListenerLogger();
			await using ToolUpdateServer server = new ToolUpdateServer(Ready, logger, FailCreate, DelayAsync);
			server.Start();
			await server.Completion.WaitAsync(TimeSpan.FromSeconds(5));
			Assert.Equal(5, Volatile.Read(ref creations));
			Assert.Equal(4, Volatile.Read(ref retries));
			Assert.Equal(4, logger.WarningCount);
			Assert.Same(exception, Assert.Single(logger.Errors));
		}

		[Fact]
		public async Task ShutdownCancelsListenerBackoffWithoutAnotherAttempt()
		{
			int creations = 0;
			TaskCompletionSource retryStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			NamedPipeServerStream FailCreate()
			{
				Interlocked.Increment(ref creations);
				throw new IOException("Injected persistent listener failure.");
			}
			async Task DelayAsync(CancellationToken cancellationToken)
			{
				retryStarted.TrySetResult();
				await Task.Delay(Timeout.Infinite, cancellationToken);
			}
			ToolUpdateServer server = new ToolUpdateServer(Ready, NullLogger<ToolUpdateServer>.Instance, FailCreate, DelayAsync);
			try
			{
				server.Start();
				await retryStarted.Task.WaitAsync(TimeSpan.FromSeconds(5));
			}
			finally
			{
				await server.DisposeAsync().AsTask().WaitAsync(TimeSpan.FromSeconds(5));
			}
			Assert.Equal(1, Volatile.Read(ref creations));
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task UnexpectedListenerFailureIsReportedBeforeDisposalAndNotRetried(bool unrelatedCancellation)
		{
			string pipeName = "ToolUpdateTests." + Guid.NewGuid().ToString("N");
			Exception failure = unrelatedCancellation ? new OperationCanceledException("Unrelated cancellation.")
				: new InvalidOperationException("Injected listener bug.");
			int creations = 0;
			int retries = 0;
			NamedPipeServerStream Create()
			{
				if (Interlocked.Increment(ref creations) == 1)
				{
					throw failure;
				}
				return CreatePipe(pipeName);
			}
			ListenerLogger logger = new ListenerLogger();
			await using ToolUpdateServer server = new ToolUpdateServer(Ready, logger, Create, _ =>
			{
				Interlocked.Increment(ref retries);
				return Task.CompletedTask;
			});
			server.Start();
			await server.Completion.WaitAsync(TimeSpan.FromSeconds(5));
			Assert.Same(failure, Assert.Single(logger.Errors));
			Assert.Equal(1, Volatile.Read(ref creations));
			Assert.Equal(0, Volatile.Read(ref retries));
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task LoggingFailureDoesNotEscapeListenerShutdown(bool clientError)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Tool update commands currently require Windows.");
			string pipeName = "ToolUpdateTests." + Guid.NewGuid().ToString("N");
			ListenerLogger logger = new ListenerLogger(throwOnLog: true);
			NamedPipeServerStream Create() => clientError ? CreatePipe(pipeName) : throw new InvalidOperationException("Injected listener bug.");
			await using ToolUpdateServer server = new ToolUpdateServer(Ready, logger, Create);
			server.Start();
			if (clientError)
			{
				using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(5));
				using NamedPipeClientStream client = new NamedPipeClientStream(".", pipeName, PipeDirection.InOut, PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly);
				await client.ConnectAsync(timeout.Token);
				await client.WriteAsync(new byte[4], timeout.Token);
				Assert.Equal(0, await client.ReadAsync(new byte[1], timeout.Token));
			}
			await server.Completion.WaitAsync(TimeSpan.FromSeconds(5));
			Assert.Single(logger.Errors);
		}

		[Fact]
		public async Task RepeatedMalformedAndDisconnectedClientsDoNotApplyListenerBackoff()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Tool update commands currently require Windows.");
			string pipeName = "ToolUpdateTests." + Guid.NewGuid().ToString("N");
			int backoffs = 0;
			int handled = 0;
			await using ToolUpdateServer server = new ToolUpdateServer(request =>
			{
				Interlocked.Increment(ref handled);
				return Ready(request);
			}, NullLogger<ToolUpdateServer>.Instance, () => CreatePipe(pipeName), _ =>
			{
				Interlocked.Increment(ref backoffs);
				return Task.CompletedTask;
			});
			server.Start();
			using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(10));
			for (int index = 0; index < 12; index++)
			{
				using NamedPipeClientStream client = new NamedPipeClientStream(".", pipeName, PipeDirection.InOut, PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly);
				await client.ConnectAsync(timeout.Token);
				if (index % 4 == 3)
				{
					await client.WriteAsync(new byte[] { 1 }, timeout.Token);
					continue; // Disconnect before finishing the header.
				}
				byte[] header = new byte[4];
				BinaryPrimitives.WriteInt32LittleEndian(header, (index % 4) switch { 0 => 0, 1 => 1, _ => 32769 });
				await client.WriteAsync(header, timeout.Token);
				if (index % 4 == 1)
				{
					await client.WriteAsync(Encoding.UTF8.GetBytes("{"), timeout.Token);
				}
				Assert.Equal(0, await client.ReadAsync(new byte[1], timeout.Token));
			}
			Assert.True((await ToolUpdateProtocol.SendAsync(new ToolUpdateRequest("status", "test"), pipeName, timeout.Token)).Ok);
			Assert.Equal(1, Volatile.Read(ref handled));
			Assert.Equal(0, Volatile.Read(ref backoffs));
		}

		[Fact]
		public async Task DelayedReaderStillReceivesTheResponseBeforePipeReuse()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Tool update commands currently require Windows.");
			string pipeName = "ToolUpdateTests." + Guid.NewGuid().ToString("N");
			TaskCompletionSource handled = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			NamedPipeServerStream? serverPipe = null;
			await using ToolUpdateServer server = new ToolUpdateServer(request =>
			{
				handled.TrySetResult();
				return Ready(request);
			}, NullLogger<ToolUpdateServer>.Instance, () => serverPipe = CreatePipe(pipeName));
			server.Start();
			using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(5));
			using (NamedPipeClientStream client = new NamedPipeClientStream(".", pipeName, PipeDirection.InOut, PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly))
			{
				await client.ConnectAsync(timeout.Token);
				await ToolUpdateProtocol.WriteAsync(client, new ToolUpdateRequest("status", "test"), timeout.Token);
				await handled.Task.WaitAsync(timeout.Token);
				// Deliberately leave the small response unread while the server finishes writing it.
				await Task.Delay(150, timeout.Token);
				Assert.NotNull(serverPipe);
				Assert.True(serverPipe.IsConnected);
				Assert.True((await ToolUpdateProtocol.ReadAsync<ToolUpdateResponse>(client, timeout.Token)).Ok);
			}
			Assert.True((await ToolUpdateProtocol.SendAsync(new ToolUpdateRequest("status", "test"), pipeName, timeout.Token)).Ok);
		}

		[Fact]
		public async Task RejectedClientCanKeepItsHandleOpenWithoutBlockingTheNextClient()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Tool update commands currently require Windows.");
			string pipeName = "ToolUpdateTests." + Guid.NewGuid().ToString("N");
			await using ToolUpdateServer server = new ToolUpdateServer(Ready, NullLogger<ToolUpdateServer>.Instance, pipeName);
			server.Start();
			using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(5));
			using NamedPipeClientStream rejected = new NamedPipeClientStream(".", pipeName, PipeDirection.InOut, PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly);
			await rejected.ConnectAsync(timeout.Token);
			await rejected.WriteAsync(new byte[4], timeout.Token);
			Assert.Equal(0, await rejected.ReadAsync(new byte[1], timeout.Token));
			Assert.True((await ToolUpdateProtocol.SendAsync(new ToolUpdateRequest("status", "test"), pipeName, timeout.Token)).Ok);
		}

		[Fact]
		public async Task UnrelatedHandlerCancellationReturnsAnErrorAndKeepsTheListenerAvailable()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Tool update commands currently require Windows.");
			string pipeName = "ToolUpdateTests." + Guid.NewGuid().ToString("N");
			int requests = 0;
			await using ToolUpdateServer server = new ToolUpdateServer(request =>
			{
				if (++requests == 1)
				{
					throw new OperationCanceledException("Not the request deadline or Toolbox shutdown.");
				}
				return Ready(request);
			}, NullLogger<ToolUpdateServer>.Instance, pipeName);
			server.Start();
			using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(5));
			ToolUpdateRequest request = new ToolUpdateRequest("status", "test");
			ToolUpdateResponse response = await ToolUpdateProtocol.SendAsync(request, pipeName, timeout.Token);
			Assert.False(response.Ok);
			Assert.Equal("error", response.State);
			Assert.True((await ToolUpdateProtocol.SendAsync(request, pipeName, timeout.Token)).Ok);
		}

		[Fact]
		public async Task DisposalReleasesTheCancellationSourceAfterARetryFailure()
		{
			CancellationToken stopping = CancellationToken.None;
			InvalidOperationException failure = new InvalidOperationException("Injected retry failure.");
			ListenerLogger logger = new ListenerLogger();
			ToolUpdateServer server = new ToolUpdateServer(Ready, logger,
				() => throw new IOException("Injected listener failure."), cancellationToken =>
				{
					stopping = cancellationToken;
					return Task.FromException(failure);
				});
			try
			{
				server.Start();
				await server.Completion.WaitAsync(TimeSpan.FromSeconds(5));
				Assert.Same(failure, Assert.Single(logger.Errors));
			}
			finally
			{
				await server.DisposeAsync().AsTask().WaitAsync(TimeSpan.FromSeconds(5));
			}
			Assert.True(stopping.IsCancellationRequested);
			Assert.Throws<ObjectDisposedException>(() => stopping.WaitHandle);
		}

		[Fact]
		public async Task ClientHoldingACompletedResponseOpenIsStillBoundedByTheRequestDeadline()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Tool update commands currently require Windows.");
			string pipeName = "ToolUpdateTests." + Guid.NewGuid().ToString("N");
			await using ToolUpdateServer server = new ToolUpdateServer(Ready, NullLogger<ToolUpdateServer>.Instance, pipeName);
			server.Start();
			using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(15));
			using NamedPipeClientStream client = new NamedPipeClientStream(".", pipeName, PipeDirection.InOut, PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly);
			await client.ConnectAsync(timeout.Token);
			await ToolUpdateProtocol.WriteAsync(client, new ToolUpdateRequest("status", "test"), timeout.Token);
			Assert.True((await ToolUpdateProtocol.ReadAsync<ToolUpdateResponse>(client, timeout.Token)).Ok);
			// Keep the client handle open. Toolbox must eventually release the listener for other tools.
			Assert.Equal(0, await client.ReadAsync(new byte[1], timeout.Token));
			Assert.True((await ToolUpdateProtocol.SendAsync(new ToolUpdateRequest("status", "test"), pipeName, timeout.Token)).Ok);
		}

		[Fact]
		public async Task ASecondRequestOnTheSameConnectionIsNotExecuted()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Tool update commands currently require Windows.");
			string pipeName = "ToolUpdateTests." + Guid.NewGuid().ToString("N");
			int handled = 0;
			await using ToolUpdateServer server = new ToolUpdateServer(request =>
			{
				Interlocked.Increment(ref handled);
				return Ready(request);
			}, NullLogger<ToolUpdateServer>.Instance, pipeName);
			server.Start();
			using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(5));
			using NamedPipeClientStream client = new NamedPipeClientStream(".", pipeName, PipeDirection.InOut, PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly);
			await client.ConnectAsync(timeout.Token);
			ToolUpdateRequest request = new ToolUpdateRequest("status", "test");
			await ToolUpdateProtocol.WriteAsync(client, request, timeout.Token);
			Assert.True((await ToolUpdateProtocol.ReadAsync<ToolUpdateResponse>(client, timeout.Token)).Ok);
			// One extra byte is enough to violate the one-request contract, without racing a multi-write frame against disconnect.
			await client.WriteAsync(new byte[] { 1 }, timeout.Token);
			Assert.Equal(0, await client.ReadAsync(new byte[1], timeout.Token));
			Assert.Equal(1, Volatile.Read(ref handled));
			Assert.True((await ToolUpdateProtocol.SendAsync(request, pipeName, timeout.Token)).Ok);
			Assert.Equal(2, Volatile.Read(ref handled));
		}
	}
}
