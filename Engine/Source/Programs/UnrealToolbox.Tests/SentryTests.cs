// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Sentry;
using Sentry.Extensibility;
using SentryException = Sentry.Protocol.SentryException;
using Sentry.Protocol.Envelopes;
using Xunit;

namespace UnrealToolbox.Tests
{
	[CollectionDefinition("Sentry", DisableParallelization = true)]
	public sealed class SentryCollection
	{
	}

	// The SDK owns a process-wide hub. These tests never use a network transport.
	internal sealed class SentryTestScope : IDisposable
	{
		internal SentryTestTransport Transport { get; } = new SentryTestTransport();
		internal ToolboxSentry Sentry { get; }
		internal SentryOptions Options { get; }

		internal SentryTestScope(bool tracingEnabled = true, double sampleRate = 1, Action<SentryOptions>? configure = null, bool logsEnabled = false)
		{
			Options = ToolboxSentry.CreateOptions(new SentryDeploySettings
			{
				Enabled = true,
				Dsn = "https://test-key@sentry.invalid/1",
				SendDefaultPii = true,
				TracingEnabled = tracingEnabled,
				TracesSampleRate = sampleRate,
				LogsEnabled = logsEnabled,
			}, "test", "test-version", true, false)!;
			Options.Transport = Transport;
			Options.DisableAppDomainUnhandledExceptionCapture();
			Options.DisableUnobservedTaskExceptionCapture();
			configure?.Invoke(Options);
			Sentry = ToolboxSentry.Initialize(Options);
		}

		internal async Task FlushAsync()
		{
			await SentrySdk.FlushAsync(TimeSpan.FromSeconds(2));
			// SDK 6.9 flush continuations can run on its sender. Do not block that sender during disposal.
			await Task.CompletedTask.ConfigureAwait(ConfigureAwaitOptions.ForceYielding);
		}
		public void Dispose() => Sentry.Dispose();
	}

	internal sealed class SentryTestTransport : ITransport
	{
		readonly ConcurrentQueue<(string? Type, JsonElement Payload)> _items = new ConcurrentQueue<(string?, JsonElement)>();
		internal IReadOnlyList<JsonElement> Events => GetItems("event");
		internal IReadOnlyList<JsonElement> Transactions => GetItems("transaction");
		internal IReadOnlyList<JsonElement> Sessions => GetItems("session");
		internal IReadOnlyList<JsonElement> Logs => GetItems("log").SelectMany(batch => batch.GetProperty("items").EnumerateArray()).ToArray();
		IReadOnlyList<JsonElement> GetItems(string type) => _items.Where(item => item.Type == type).Select(item => item.Payload).ToArray();

		public async Task SendEnvelopeAsync(Envelope envelope, CancellationToken cancellationToken = default)
		{
			foreach (EnvelopeItem item in envelope.Items)
			{
				using MemoryStream stream = new MemoryStream();
				await item.Payload.SerializeAsync(stream, null, cancellationToken);
				using JsonDocument document = JsonDocument.Parse(stream.ToArray());
				_items.Enqueue((item.TryGetType(), document.RootElement.Clone()));
			}
		}
	}

	[Collection("Sentry")]
	public sealed class SentryTests
	{


		[Fact]
		public async Task StructuredLogsKeepLocalDiagnosticsAndContextWithoutCreatingIssues()
		{
			using SentryTestScope scope = new SentryTestScope(logsEnabled: true);
			LocalTestLogger local = new LocalTestLogger();
			using (ToolboxLoggerProvider provider = new ToolboxLoggerProvider(local, scope.Sentry))
			{
				ILogger logger = provider.CreateLogger("UnrealToolbox.ToolCatalog");
				using (logger.BeginScope(new Dictionary<string, object?> { ["ToolId"] = "sample-tool", ["Attempt"] = 2 }))
				using (ToolboxSentry.Operation? operation = scope.Sentry.StartOperation("tool.install"))
				{
					logger.LogInformation("Starting install with literal {{braces}}");
					logger.LogError(new IOException("ordinary failure", new InvalidOperationException("inner detail")), "Install failed");
					operation?.SetOutcome("failed", SpanStatus.InternalError);
				}
			}
			Assert.True(SentrySdk.IsEnabled);
			await scope.FlushAsync();
			Assert.Equal(2, local.Messages.Count);
			Assert.Equal(2, scope.Transport.Logs.Count);
			Assert.Empty(scope.Transport.Events);
			JsonElement transaction = Assert.Single(scope.Transport.Transactions);
			foreach (JsonElement log in scope.Transport.Logs)
			{
				JsonElement attributes = log.GetProperty("attributes");
				Assert.Equal("sample-tool", attributes.GetProperty("toolbox.ToolId").GetProperty("value").GetString());
				Assert.Equal(2, attributes.GetProperty("toolbox.Attempt").GetProperty("value").GetInt32());
				Assert.Equal(Environment.UserName, attributes.GetProperty("user.name").GetProperty("value").GetString());
				Assert.Equal(Environment.MachineName, attributes.GetProperty("server.address").GetProperty("value").GetString());
				Assert.Equal("UnrealToolbox@test-version", attributes.GetProperty("sentry.release").GetProperty("value").GetString());
				Assert.Equal(transaction.GetProperty("contexts").GetProperty("trace").GetProperty("trace_id").GetString(),
					log.GetProperty("trace_id").GetString());
			}
			Assert.Contains(scope.Transport.Logs, log => log.GetProperty("body").GetString()!.Contains("{braces}", StringComparison.Ordinal));
			Assert.Contains(scope.Transport.Logs, log => log.GetProperty("body").GetString()!.Contains("inner detail", StringComparison.Ordinal));
			using (ToolboxLoggerProvider provider = new ToolboxLoggerProvider(local, scope.Sentry))
			{
				provider.CreateLogger("UnrealToolbox.ToolCatalog").LogInformation("Outside the finished operation");
			}
			await scope.FlushAsync();
			Assert.False(scope.Transport.Logs.Last().TryGetProperty("span_id", out _));
		}

		[Theory]
		[InlineData(true, false)]
		[InlineData(false, true)]
		public async Task LoggingAndTracingSwitchesRemainIndependent(bool logsEnabled, bool tracingEnabled)
		{
			using SentryTestScope scope = new SentryTestScope(tracingEnabled, logsEnabled: logsEnabled);
			LocalTestLogger local = new LocalTestLogger();
			using ToolboxLoggerProvider provider = new ToolboxLoggerProvider(local, scope.Sentry);
			provider.CreateLogger("UnrealToolbox.ToolCatalog").LogInformation("Independent logging");
			using (ToolboxSentry.Operation? operation = scope.Sentry.StartOperation("test.operation"))
			{
				operation?.SetOutcome("success");
			}
			scope.Sentry.CaptureException(new IOException("handled"), "test");
			await scope.FlushAsync();
			Assert.Single(local.Messages);
			Assert.Equal(logsEnabled ? 1 : 0, scope.Transport.Logs.Count);
			Assert.Equal(tracingEnabled ? 1 : 0, scope.Transport.Transactions.Count);
			Assert.Single(scope.Transport.Events);
			Assert.NotEmpty(scope.Transport.Sessions);
		}

		[Fact]
		public async Task RemoteLevelsDoNotChangeLocalLevelsOrDependOnLocalFiltering()
		{
			using SentryTestScope scope = new SentryTestScope(logsEnabled: true);
			LocalTestLogger local = new LocalTestLogger();
			using ToolboxLoggerProvider provider = new ToolboxLoggerProvider(local, scope.Sentry);
			ILogger toolbox = provider.CreateLogger("UnrealToolbox.ToolCatalog");
			ILogger dependency = provider.CreateLogger("EpicGames.Horde.HordeClient");
			toolbox.LogDebug("local debug");
			toolbox.LogInformation("toolbox information");
			dependency.LogInformation("local dependency information");
			dependency.LogWarning("dependency warning");
			provider.CreateLogger("Sentry.Transport").LogWarning("local SDK warning");
			Assert.Equal(5, local.Messages.Count);
			local.Enabled = false;
			toolbox.LogWarning("remote warning while local is filtered");
			await scope.FlushAsync();
			Assert.Equal(3, scope.Transport.Logs.Count);
			Assert.Equal(5, local.Messages.Count);
			Assert.DoesNotContain(scope.Transport.Logs, log => log.GetProperty("body").GetString()!.StartsWith("local", StringComparison.Ordinal));
		}

		[Fact]
		public async Task RawProcessAndCredentialFieldsStayLocalWithoutRemovingNormalDiagnostics()
		{
			using SentryTestScope scope = new SentryTestScope(logsEnabled: true);
			LocalTestLogger local = new LocalTestLogger();
			using ToolboxLoggerProvider provider = new ToolboxLoggerProvider(local, scope.Sentry);
			ILogger catalog = provider.CreateLogger("UnrealToolbox.ToolCatalog");
			catalog.LogInformation("{ToolName}> Running {FileName} {Arguments}", "sample", @"C:\Tools\install.exe", "synthetic-secret-marker");
			catalog.LogInformation("{ToolName}> {Line}", "sample", "synthetic-secret-marker");
			catalog.LogInformation("Unexpected credential {AccessToken}", "synthetic-secret-marker");
			ILogger extension = provider.CreateLogger("UnrealToolbox.ConfiguredToolExtensionProvider");
			extension.LogWarning("Tool Extension {OperationName} stderr for {Host} {Kind} {Id}: {StandardError}", "install", "host", "kind", "id", "synthetic-secret-marker");
			extension.LogWarning("Tool Extension {OperationName} failed for {Host} {Kind} {Id}: {Message}", "install", "host", "kind", "id", "synthetic-secret-marker");
			extension.LogWarning("Tool Extension query failed: {Message}", "synthetic-secret-marker");
			provider.CreateLogger("UnrealToolbox.ToolExtensionProcessRunner").LogWarning("Failed to open Tool Extension setup URL {Url}: {Message}", "https://user:synthetic-secret-marker@example.invalid/?token=synthetic-secret-marker", "synthetic-secret-marker");
			catalog.LogWarning("Authentication required for github.internal. State at {Path}", @"C:\Tools\state.json");
			await scope.FlushAsync();
			Assert.Equal(8, local.Messages.Count);
			Assert.Contains(local.Messages, message => message.Contains("synthetic-secret-marker", StringComparison.Ordinal));
			Assert.Equal(4, scope.Transport.Logs.Count);
			foreach (JsonElement log in scope.Transport.Logs)
			{
				Assert.DoesNotContain("synthetic-secret-marker", log.GetRawText(), StringComparison.Ordinal);
			}
			Assert.Contains(scope.Transport.Logs, log => log.GetProperty("body").GetString()!.Contains("Authentication required for github.internal", StringComparison.Ordinal));
		}

		[Fact]
		public void ImmediateShutdownFlushesLogBatchAndFailingLogPolicyDoesNotAffectLocalLogging()
		{
			SentryTestScope scope = new SentryTestScope(logsEnabled: true);
			LocalTestLogger local = new LocalTestLogger();
			using ToolboxLoggerProvider provider = new ToolboxLoggerProvider(local, scope.Sentry);
			ILogger logger = provider.CreateLogger("UnrealToolbox.ToolCatalog");
			scope.Options.SetBeforeSendLog(_ => throw new InvalidOperationException("policy failure"));
			logger.LogWarning("local log survives");
			scope.Options.SetBeforeSendLog(log => log);
			logger.LogInformation("flush before the batching timer");
			scope.Dispose();
			Assert.Equal(2, local.Messages.Count);
			Assert.Single(scope.Transport.Logs);
			Assert.False(SentrySdk.IsEnabled);
		}

		[Theory]
		[InlineData("disk-full")]
		[InlineData("handle-disk-full")]
		[InlineData("io")]
		[InlineData("access")]
		public async Task LocalLoggingIoFailuresDoNotInterruptWorkOrRemoteLoggingAsync(string failureKind)
		{
			Exception failure = failureKind switch
			{
				"disk-full" => new IOException("Disk full", unchecked((int)0x80070070)),
				"handle-disk-full" => new IOException("Disk full", unchecked((int)0x80070027)),
				"io" => new IOException("Other I/O failure"),
				"access" => new UnauthorizedAccessException("Access denied"),
				_ => throw new ArgumentException("Unknown failure", nameof(failureKind))
			};
			using SentryTestScope scope = new SentryTestScope(logsEnabled: true);
			LocalTestLogger local = new LocalTestLogger { Failure = failure };
			using ILoggerFactory factory = LoggerFactory.Create(builder => builder.AddProvider(new ToolboxLoggerProvider(local, scope.Sentry)));
			ILogger logger = factory.CreateLogger("UnrealToolbox.ToolExtensionCatalog");
			logger.LogWarning(new InvalidOperationException("Original refresh failure"), "Refresh failed for {ToolId}", "sample-tool");
			await scope.FlushAsync();

			JsonElement log = Assert.Single(scope.Transport.Logs);
			Assert.Contains("Refresh failed for sample-tool", log.GetProperty("body").GetString(), StringComparison.Ordinal);
			Assert.Contains("Original refresh failure", log.GetProperty("body").GetString(), StringComparison.Ordinal);
			Assert.Equal("sample-tool", log.GetProperty("attributes").GetProperty("toolbox.ToolId").GetProperty("value").GetString());
			Assert.Empty(scope.Transport.Events);

			local.Failure = null;
			logger.LogInformation("Local logging recovered");
			Assert.Contains("Local logging recovered", Assert.Single(local.Messages), StringComparison.Ordinal);
		}

		[Theory]
		[InlineData("programming")]
		[InlineData("disposed")]
		[InlineData("cancellation")]
		public void OtherLocalLoggingFailuresAreNotSwallowed(string failureKind)
		{
			Exception failure = failureKind switch
			{
				"programming" => new InvalidOperationException("Other failure"),
				"disposed" => new ObjectDisposedException("Logger"),
				"cancellation" => new OperationCanceledException(),
				_ => throw new ArgumentException("Unknown failure", nameof(failureKind))
			};
			LocalTestLogger local = new LocalTestLogger { Failure = failure };
			using ILoggerFactory factory = LoggerFactory.Create(builder => builder.AddProvider(new ToolboxLoggerProvider(local)));
			AggregateException exception = Assert.Throws<AggregateException>(() => factory.CreateLogger("UnrealToolbox.Test").LogWarning("Warning"));
			Assert.Same(failure, Assert.Single(exception.InnerExceptions));
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public void CallerFormatterIoFailuresAreNotSwallowed(bool ioFailure)
		{
			Exception failure = ioFailure ? new IOException("Formatter failed") : new UnauthorizedAccessException("Formatter failed");
			LocalTestLogger local = new LocalTestLogger();
			using ILoggerFactory factory = LoggerFactory.Create(builder => builder.AddProvider(new ToolboxLoggerProvider(local)));
			// A preformatted event reaches the local formatter without calling it during state conversion.
			LogEvent entry = new LogEvent(DateTime.UtcNow, LogLevel.Warning, new EventId(7), "Original event", null, null, null);
			AggregateException exception = Assert.Throws<AggregateException>(() => factory.CreateLogger("UnrealToolbox.Test")
				.Log(LogLevel.Warning, entry.Id, entry, null, (_, _) => throw failure));
			Assert.Same(failure, Assert.Single(exception.InnerExceptions));
			Assert.Empty(local.Messages);
		}

		sealed class LocalTestLogger : ILogger
		{
			internal ConcurrentQueue<string> Messages { get; } = new ConcurrentQueue<string>();
			internal bool Enabled { get; set; } = true;
			internal Exception? Failure { get; set; }
			public bool IsEnabled(LogLevel level) => Enabled;
			public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
			public void Log<TState>(LogLevel level, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
			{
				if (Failure != null)
				{
					throw Failure;
				}
				Messages.Enqueue(formatter(state, exception));
			}
		}

		[Fact]
		public async Task StalledTransportCannotLeaveSdkEnabledAfterShutdownReturns()
		{
			BlockingTransport transport = new BlockingTransport();
			SentryTestScope scope = new SentryTestScope(configure: options => options.Transport = transport);
			await transport.Started.Task.WaitAsync(TimeSpan.FromSeconds(5));
			System.Diagnostics.Stopwatch stopwatch = System.Diagnostics.Stopwatch.StartNew();
			try
			{
				scope.Dispose();
				Assert.False(SentrySdk.IsEnabled);
				Assert.Equal(TimeSpan.Zero, scope.Options.ShutdownTimeout);
				Assert.True(stopwatch.Elapsed < TimeSpan.FromSeconds(4), "Diagnostics spent more than one shutdown budget.");
			}
			finally
			{
				transport.Release.TrySetResult();
				scope.Dispose();
			}
		}


		[Fact]
		public async Task StalledLogBatchKeepsTheSameBoundedShutdown()
		{
			BlockingTransport transport = new BlockingTransport(logsOnly: true);
			SentryTestScope scope = new SentryTestScope(logsEnabled: true, configure: options => options.Transport = transport);
			using ToolboxLoggerProvider provider = new ToolboxLoggerProvider(new LocalTestLogger(), scope.Sentry);
			provider.CreateLogger("UnrealToolbox.Test").LogInformation("stalled log batch");
			Task flush = scope.FlushAsync();
			await transport.Started.Task.WaitAsync(TimeSpan.FromSeconds(5));
			System.Diagnostics.Stopwatch stopwatch = System.Diagnostics.Stopwatch.StartNew();
			try
			{
				scope.Dispose();
				Assert.False(SentrySdk.IsEnabled);
				Assert.True(stopwatch.Elapsed < TimeSpan.FromSeconds(4), "Log transport exceeded the single shutdown budget.");
			}
			finally
			{
				transport.Release.TrySetResult();
				await flush;
				scope.Dispose();
			}
		}

		sealed class BlockingTransport : ITransport
		{
			readonly bool _logsOnly;
			internal BlockingTransport(bool logsOnly = false) => _logsOnly = logsOnly;
			internal TaskCompletionSource Started { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			internal TaskCompletionSource Release { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			public Task SendEnvelopeAsync(Envelope envelope, CancellationToken cancellationToken = default)
			{
				if (_logsOnly && !envelope.Items.Any(item => item.TryGetType() == "log"))
				{
					return Task.CompletedTask;
				}
				Started.TrySetResult();
				return Release.Task;
			}
		}

		[Theory]
		[InlineData(false, true, false)]
		[InlineData(true, false, false)]
		[InlineData(true, true, true)]
		public void CopiedInternalSettingsCannotBypassDeploymentGates(bool enabled, bool restricted, bool licensee)
		{
			SentryDeploySettings settings = new SentryDeploySettings { Enabled = enabled, Dsn = "https://key@sentry.invalid/1" };
			Assert.Null(ToolboxSentry.CreateOptions(settings, "test", "1", restricted, licensee));
			Assert.Null(ToolboxSentry.CreateOptions(null, "test", "1", true, false));
		}

		[Theory]
		[InlineData("")]
		[InlineData("https://sentry.invalid/1")]
		[InlineData("http://key@sentry.invalid/1")]
		[InlineData("https://key:secret@sentry.invalid/1")]
		[InlineData("https://key@sentry.invalid/")]
		[InlineData("https://key@sentry.invalid/1?token=secret")]
		public void InvalidDsnFailsClosedWithoutConsultingEnvironment(string dsn)
		{
			Assert.Null(ToolboxSentry.CreateOptions(new SentryDeploySettings { Enabled = true, Dsn = dsn },
				"test", "1", true, false));
		}

		[Theory]
		[InlineData(false, 1)]
		[InlineData(true, 0)]
		[InlineData(true, -1)]
		[InlineData(true, 2)]
		[InlineData(true, Double.NaN)]
		[InlineData(true, Double.PositiveInfinity)]
		public async Task TracingOffOrInvalidSamplingKeepsErrorsAndSessions(bool enabled, double rate)
		{
			using SentryTestScope scope = new SentryTestScope(enabled, rate);
			Assert.Null(scope.Sentry.StartOperation("test.operation"));
			Assert.Null(scope.Sentry.StartChild("test.child"));
			scope.Sentry.CaptureException(new IOException("ordinary diagnostic"), "test.operation");
			await scope.FlushAsync();
			Assert.Single(scope.Transport.Events);
			Assert.NotEmpty(scope.Transport.Sessions);
			Assert.Empty(scope.Transport.Transactions);
		}

		[Fact]
		public async Task TransactionGuardRejectsForcedSamplingWhenTracingIsOff()
		{
			using SentryTestScope scope = new SentryTestScope(false, configure: options => options.TracesSampleRate = 1);
			using (ITransactionTracer transaction = SentrySdk.StartTransaction("forced", "forced"))
			{
				transaction.Finish(SpanStatus.Ok);
			}
			await scope.FlushAsync();
			Assert.Empty(scope.Transport.Transactions);
		}

		[Fact]
		public async Task NormalDiagnosticTextAndIdentitySurviveWithoutArbitraryExceptionData()
		{
			using SentryTestScope scope = new SentryTestScope();
			Exception exception;
			try
			{
				throw new IOException(@"Unable to write C:\Tools\state.json on build-server", new InvalidOperationException("Authentication required for github.internal"));
			}
			catch (Exception failure)
			{
				exception = failure;
			}
			exception.Data["access_token"] = "synthetic-credential-marker";
			exception.Data["HResult"] = "synthetic-credential-marker";
			exception.Data["sentry:tag:access_token"] = "synthetic-credential-marker";
			exception.Data["sentry:tag:operation"] = 42;
			exception.Data["sentry:context:runtime"] = null;
			exception.InnerException!.Data["sentry:context:credentials"] = new Dictionary<string, object> { ["token"] = "synthetic-credential-marker" };
			exception.InnerException!.Data["configuration"] = "synthetic-credential-marker";
			scope.Sentry.CaptureException(exception, "state.persist");
			await scope.FlushAsync();

			JsonElement payload = Assert.Single(scope.Transport.Events);
			string json = payload.GetRawText();
			Assert.Contains("Unable to write", json, StringComparison.Ordinal);
			Assert.Contains("state.json on build-server", json, StringComparison.Ordinal);
			Assert.Contains("Authentication required for github.internal", json, StringComparison.Ordinal);
			Assert.Contains(nameof(NormalDiagnosticTextAndIdentitySurviveWithoutArbitraryExceptionData), json, StringComparison.Ordinal);
			Assert.DoesNotContain("synthetic-credential-marker", json, StringComparison.Ordinal);
			Assert.Equal(Environment.UserName, payload.GetProperty("user").GetProperty("username").GetString());
			Assert.Equal(Environment.MachineName, payload.GetProperty("server_name").GetString());
			Assert.Equal("state.persist", payload.GetProperty("tags").GetProperty("operation").GetString());
			Assert.True(payload.GetProperty("contexts").TryGetProperty("runtime", out _));
		}

		[Fact]
		public void OriginalExceptionIsCapturedOnceAndFatalSessionIsCrashed()
		{
			SentryTestScope scope = new SentryTestScope();
			IOException failure = new IOException("terminating failure");
			scope.Sentry.CaptureException(failure, "application lifetime", terminating: true);
			scope.Sentry.CaptureException(failure, "application lifetime", terminating: true);
			scope.Dispose();

			JsonElement payload = Assert.Single(scope.Transport.Events);
			JsonElement mechanism = payload.GetProperty("exception").GetProperty("values")[0].GetProperty("mechanism");
			Assert.False(mechanism.GetProperty("handled").GetBoolean());
			Assert.Contains(scope.Transport.Sessions, session => session.TryGetProperty("status", out System.Text.Json.JsonElement status) && status.GetString() == "crashed");
			Assert.DoesNotContain(scope.Transport.Sessions, session => session.TryGetProperty("status", out System.Text.Json.JsonElement status) && status.GetString() == "exited");
			Assert.False(SentrySdk.IsEnabled);
		}

		[Fact]
		public void DroppedFatalEventStillMarksTheProcessSessionCrashed()
		{
			SentryTestScope scope = new SentryTestScope(configure: options => options.SetBeforeSend(_ => null));
			scope.Sentry.CaptureException(new IOException("fatal"), "startup", terminating: true);
			scope.Dispose();
			Assert.Empty(scope.Transport.Events);
			Assert.Contains(scope.Transport.Sessions, session => session.TryGetProperty("status", out System.Text.Json.JsonElement status) && status.GetString() == "crashed");
		}

		[Fact]
		public async Task HandledFailureDoesNotCrashSessionAndDisposalIsIdempotent()
		{
			SentryTestScope scope = new SentryTestScope();
			scope.Sentry.CaptureException(new IOException("handled"), "tool.install");
			await scope.FlushAsync();
			Assert.True(SentrySdk.IsEnabled);
			scope.Dispose();
			int sessionCount = scope.Transport.Sessions.Count;
			scope.Dispose();
			Assert.Equal(sessionCount, scope.Transport.Sessions.Count);
			Assert.Contains(scope.Transport.Sessions, session => session.TryGetProperty("status", out System.Text.Json.JsonElement status) && status.GetString() == "exited");
			Assert.DoesNotContain(scope.Transport.Sessions, session => session.TryGetProperty("status", out System.Text.Json.JsonElement status) && status.GetString() == "crashed");
		}

		[Fact]
		public async Task ParallelRootsAndTheirChildrenStaySeparate()
		{
			using SentryTestScope scope = new SentryTestScope(logsEnabled: true);
			using ToolboxLoggerProvider provider = new ToolboxLoggerProvider(new LocalTestLogger(), scope.Sentry);
			ILogger logger = provider.CreateLogger("UnrealToolbox.Test");
			TaskCompletionSource ready = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int started = 0;
			async Task RunAsync(string name)
			{
				using ToolboxSentry.Operation? root = scope.Sentry.StartOperation(name);
				if (Interlocked.Increment(ref started) == 2)
				{
					ready.SetResult();
				}
				await ready.Task;
				using (ToolboxSentry.Operation? child = scope.Sentry.StartChild(name + ".child"))
				{
					await Task.Yield();
					logger.LogInformation("Operation {Name}", name);
					child?.SetOutcome("success");
				}
				root?.SetOutcome("success");
			}
			await Task.WhenAll(RunAsync("first"), RunAsync("second"));
			await scope.FlushAsync();
			Assert.Equal(2, scope.Transport.Transactions.Count);
			foreach (JsonElement transaction in scope.Transport.Transactions)
			{
				string? name = transaction.GetProperty("transaction").GetString();
				JsonElement child = Assert.Single(transaction.GetProperty("spans").EnumerateArray());
				Assert.Equal(name + ".child", child.GetProperty("op").GetString());
				JsonElement log = Assert.Single(scope.Transport.Logs, entry => entry.GetProperty("body").GetString() == "Operation " + name);
				Assert.Equal(child.GetProperty("span_id").GetString(), log.GetProperty("span_id").GetString());
				Assert.Equal(transaction.GetProperty("contexts").GetProperty("trace").GetProperty("trace_id").GetString(), log.GetProperty("trace_id").GetString());
				Assert.Equal(transaction.GetProperty("contexts").GetProperty("trace").GetProperty("span_id").GetString(),
					child.GetProperty("parent_span_id").GetString());
			}
			Assert.Null(scope.Sentry.StartChild("outside_operation"));
		}

		[Fact]
		public void PayloadCallbackFailureDropsTheEvent()
		{
			static IEnumerable<SentryException> BrokenExceptions()
			{
				yield return new SentryException();
				throw new InvalidOperationException("bad diagnostic enumerable");
			}
			Assert.Null(ToolboxSentry.FilterEvent(new SentryEvent { SentryExceptions = BrokenExceptions() }));
		}

		[Fact]
		public void InternalDryRunUsesNonNetworkTransportWithSessionsEnabled()
		{
			SentryOptions options = ToolboxSentry.CreateOptions(new SentryDeploySettings
			{
				Enabled = true,
				Dsn = "https://key@sentry.invalid/1",
				DryRun = true,
				LogsEnabled = true,
				TracingEnabled = true,
				TracesSampleRate = 1,
			}, "test", "1", true, false)!;
			Assert.NotNull(options.Transport);
			options.DisableAppDomainUnhandledExceptionCapture();
			options.DisableUnobservedTaskExceptionCapture();
			using ToolboxSentry owner = ToolboxSentry.Initialize(options);
			Assert.True(SentrySdk.IsEnabled);
			Assert.True(options.AutoSessionTracking);
			owner.CaptureException(new IOException("dry run"), "test");
			using ToolboxLoggerProvider provider = new ToolboxLoggerProvider(new LocalTestLogger(), owner);
			provider.CreateLogger("UnrealToolbox.Test").LogInformation("dry run log");
			using ToolboxSentry.Operation? operation = owner.StartOperation("test");
			operation?.SetOutcome("success");
		}

		[Fact]
		public void SdkExtrasRemainOffWhileTracingIsEnabled()
		{
			using SentryTestScope scope = new SentryTestScope();
			Assert.False(scope.Options.EnableLogs);
			Assert.False(scope.Options.EnableMetrics);
			Assert.Equal(0, scope.Options.ProfilesSampleRate);
			Assert.Null(scope.Options.CacheDirectoryPath);
			Assert.Empty(scope.Options.TracePropagationTargets);
		}
	}
}
