// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Xunit;

namespace UnrealToolbox.Tests
{
	// Trace listeners are process-wide, so Trace output from parallel tests would reach the captured Epic text sink.
	[CollectionDefinition("Trace listeners", DisableParallelization = true)]
	public sealed class TraceListenerCollection
	{
	}

	[Collection("Trace listeners")]
	public class ToolboxLoggerProviderTests
	{
		[Fact]
		public void EpicTextSinkRetainsFailureReasonInnerExceptionAndStack()
		{
			using StringWriter output = new StringWriter();
			using TextWriterTraceListener listener = new TextWriterTraceListener(output);
			using DefaultLoggerProvider epicProvider = new DefaultLoggerProvider();
			ILogger inner = epicProvider.CreateLogger("Deployment");
			using IDisposable loggerLifetime = Assert.IsAssignableFrom<IDisposable>(inner);
			using ToolboxLoggerProvider provider = new ToolboxLoggerProvider(inner);
			Exception exception = CreateDeploymentException();
			Trace.Listeners.Add(listener);
			try
			{
				provider.CreateLogger("Deployment").LogWarning(exception, "Error updating marketplace deployment.");
				string text = output.ToString();
				Assert.Contains("Error updating marketplace deployment.", text, StringComparison.Ordinal);
				Assert.Contains("Unable to promote staging directory.", text, StringComparison.Ordinal);
				Assert.Contains("System.UnauthorizedAccessException", text, StringComparison.Ordinal);
				Assert.Contains("Simulated staging access denied.", text, StringComparison.Ordinal);
				Assert.Contains(nameof(CreateDeploymentException), text, StringComparison.Ordinal);
				string[] lines = text.Split(Environment.NewLine, StringSplitOptions.RemoveEmptyEntries);
				Assert.All(lines, line => Assert.Matches(@"^\[\d{4}-\d{2}-\d{2}T.+\+00:00\] \[Warning\] \[Deployment\] ", line));
			}
			finally
			{
				Trace.Listeners.Remove(listener);
			}
		}

		[Fact]
		public void DiagnosticFormattingPreservesStructuredStateAndScope()
		{
			CapturingLogger inner = new CapturingLogger();
			using (ToolboxLoggerProvider provider = new ToolboxLoggerProvider(inner))
			{
				ILogger logger = provider.CreateLogger("UGS");
				KeyValuePair<string, object?>[] scopeState = { new KeyValuePair<string, object?>("OperationId", "operation") };
				using IDisposable? scope = logger.BeginScope(scopeState);
				KeyValuePair<string, object?>[] state = { new KeyValuePair<string, object?>("ToolId", "launch-it") };
				Exception exception = CreateDeploymentException();
				EventId eventId = new EventId(42);
				logger.Log(LogLevel.Error, eventId, state, exception, (_, _) => "Deployment failed");

				LogEvent entry = Assert.IsType<LogEvent>(inner.State);
				Assert.Equal("UGS", entry.GetProperty("Category"));
				Assert.Equal("operation", entry.GetProperty("OperationId"));
				Assert.Equal("launch-it", entry.GetProperty("ToolId"));
				Assert.Empty(inner.Scopes);
				Assert.Same(exception, inner.Exception);
				Assert.Equal(eventId, inner.EventId);
				Assert.Equal(LogLevel.Error, inner.Level);
				Assert.Contains("[Error] [UGS] Deployment failed\n", inner.Text, StringComparison.Ordinal);
			}
			Assert.False(inner.Disposed); // App disposal must not close the process-owned file logger.
		}

		[Fact]
		public void PlainMessagesHaveContextAndDisabledMessagesAreNotFormatted()
		{
			CapturingLogger inner = new CapturingLogger();
			using ToolboxLoggerProvider provider = new ToolboxLoggerProvider(inner);
			ILogger logger = provider.CreateLogger("Test");
			logger.LogInformation("Updated {ToolId}", "launch-it");
			Assert.Matches(@"^\[\d{4}-\d{2}-\d{2}T.+\+00:00\] \[Information\] \[Test\] Updated launch-it$", inner.Text);
			Assert.Null(inner.Exception);
			Assert.Equal(1, inner.Count);

			inner.Enabled = false;
			Assert.False(logger.IsEnabled(LogLevel.Error));
			logger.Log(LogLevel.Error, new EventId(), "ignored", CreateDeploymentException(),
				(_, _) => throw new InvalidOperationException("Disabled logs must not be formatted."));
			Assert.Equal(1, inner.Count);
			Assert.Empty(inner.Scopes);
		}

		[Fact]
		public void AggregateFailuresKeepEveryCause()
		{
			CapturingLogger inner = new CapturingLogger();
			using ToolboxLoggerProvider provider = new ToolboxLoggerProvider(inner);
			AggregateException exception = new AggregateException(new IOException("First failure"), new TimeoutException("Second failure"));
			provider.CreateLogger("Test").LogWarning(exception, "Background work failed");
			Assert.Contains("System.IO.IOException: First failure", inner.Text, StringComparison.Ordinal);
			Assert.Contains("System.TimeoutException: Second failure", inner.Text, StringComparison.Ordinal);
		}

		[Fact]
		public void EveryMultilineMessageLineHasTheSameEventContext()
		{
			DateTimeOffset timestamp = new DateTimeOffset(2026, 8, 29, 12, 34, 56, TimeSpan.Zero);
			string text = ToolboxLoggerProvider.FormatMessage(timestamp, LogLevel.Information, "Test", "First\nSecond\r\nThird\rFourth", null);
			string[] lines = text.Split('\n');
			Assert.Equal(4, lines.Length);
			Assert.All(lines, line => Assert.StartsWith("[2026-08-29T12:34:56.0000000+00:00] [Information] [Test] ", line, StringComparison.Ordinal));
		}

		[Fact]
		public async Task ConcurrentCategoriesAndScopesDoNotLeakIntoOtherOperationsAsync()
		{
			CapturingLogger inner = new CapturingLogger();
			using ToolboxLoggerProvider provider = new ToolboxLoggerProvider(inner);
			ILogger first = provider.CreateLogger("First");
			ILogger second = provider.CreateLogger("Second");
			TaskCompletionSource entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			Task worker = Task.Run(async () =>
			{
				using IDisposable? scope = first.BeginScope(new Dictionary<string, object?> { ["OperationId"] = "first-operation" });
				entered.SetResult();
				await release.Task;
				first.LogInformation("First event");
			});
			await entered.Task;
			try
			{
				second.LogInformation("Second event");
				LogEvent entry = Assert.IsType<LogEvent>(inner.State);
				Assert.Equal("Second", entry.GetProperty("Category"));
				Assert.False(entry.TryGetProperty("OperationId", out _));
			}
			finally
			{
				release.SetResult();
				await worker;
			}
			LogEvent firstEntry = Assert.IsType<LogEvent>(inner.State);
			Assert.Equal("First", firstEntry.GetProperty("Category"));
			Assert.Equal("first-operation", firstEntry.GetProperty("OperationId"));
			second.LogInformation("After scope");
			Assert.False(Assert.IsType<LogEvent>(inner.State).TryGetProperty("OperationId", out _));
		}

		[Theory]
		[InlineData(DateTimeKind.Utc)]
		[InlineData(DateTimeKind.Unspecified)]
		public void PreformattedEventsKeepTheirMetadataAndAreNotModified(DateTimeKind kind)
		{
			CapturingLogger inner = new CapturingLogger();
			using ToolboxLoggerProvider provider = new ToolboxLoggerProvider(inner);
			LogEvent source = new LogEvent(new DateTime(2001, 2, 3, 4, 5, 6, kind), LogLevel.Warning, new EventId(7), "Original event", null, null, null);
			source.AddProperty("ToolId", "tool");
			provider.CreateLogger("First").Log(LogLevel.Warning, source.Id, source, null, (entry, _) => entry.Message);
			LogEvent captured = Assert.IsType<LogEvent>(inner.State);
			Assert.NotSame(source, captured);
			Assert.Equal(source.Time, captured.Time);
			Assert.Equal("[2001-02-03T04:05:06.0000000+00:00] [Warning] [First] Original event", inner.Text);
			Assert.Equal(source.Message, captured.Message);
			Assert.Equal("tool", captured.GetProperty("ToolId"));
			Assert.Equal("First", captured.GetProperty("Category"));
			Assert.False(source.TryGetProperty("Category", out _));
		}

		[Theory]
		[InlineData(true)]
		[InlineData(false)]
		public void StartupHeaderIdentifiesTheProcessAndEffectiveFeaturesWithoutDumpingConfiguration(bool telemetryEnabled)
		{
			const string Secret = "must-not-appear-in-startup-log";
			DeploySettings settings = new DeploySettings();
			settings.SelfUpdate.Enabled = true;
			settings.HordeAgent.Enabled = true;
			settings.HordeProxy.Enabled = true;
			settings.GitHubMarketplace.DefaultServerUrl = "https://example.invalid/?token=" + Secret;
			settings.Telemetry.EndpointUrl = "https://example.invalid/" + Secret;
			settings.Telemetry.Enabled = telemetryEnabled;
			settings.Telemetry.DryRun = true;
			settings.ToolExtensions.Sources.Add(new ToolExtensionSourceDeploySettings { Url = Secret });
			settings.ToolExtensions.Sources.Add(new ToolExtensionSourceDeploySettings { Enabled = false, Url = Secret });
			CapturingLogger inner = new CapturingLogger();
			using ToolboxLoggerProvider provider = new ToolboxLoggerProvider(inner);

			ToolboxStartupDiagnostics.LogStartup(provider.CreateLogger("Startup"), settings, App.GetRuntimeFeatures(settings, isWindows: false));

			string text = String.Join(Environment.NewLine, inner.Messages);
			Assert.Contains("Starting Unreal Toolbox " + App.GetAppVersion(), text, StringComparison.Ordinal);
			Assert.Contains("Executable: " + Environment.ProcessPath, text, StringComparison.Ordinal);
			Assert.Contains("Application directory: " + AppContext.BaseDirectory, text, StringComparison.Ordinal);
			Assert.Contains("Process: " + Environment.ProcessId, text, StringComparison.Ordinal);
			Assert.Contains("Data directory: " + Program.DataDir.FullName, text, StringComparison.Ordinal);
			Assert.Contains("Startup-*.log", text, StringComparison.Ordinal);
			Assert.Contains("SelfUpdate=False", text, StringComparison.Ordinal);
			Assert.Contains("HordeAgent=False", text, StringComparison.Ordinal);
			Assert.Contains("HordeProxy=True", text, StringComparison.Ordinal);
			Assert.Contains("ExtensionSources=1", text, StringComparison.Ordinal);
			Assert.Contains($"TelemetryEnabled={telemetryEnabled}", text, StringComparison.Ordinal);
			Assert.Equal(telemetryEnabled, Assert.IsType<LogEvent>(inner.State).GetProperty<bool>("TelemetryEnabled"));
			Assert.DoesNotContain("TelemetryConfigured", text, StringComparison.Ordinal);
			Assert.Contains("TelemetryDryRun=True", text, StringComparison.Ordinal);
			Assert.DoesNotContain(Secret, text, StringComparison.Ordinal);
		}

		[Fact]
		public void EarlyFailuresHaveUniqueDiagnosticsWithoutTouchingResidentLogs()
		{
			string directory = Path.Combine(Path.GetTempPath(), "ToolboxStartupTests-" + Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(directory);
			try
			{
				string residentLog = Path.Combine(directory, "Log.txt");
				string backup = Path.Combine(directory, "Log-backup.txt");
				File.WriteAllText(residentLog, "Resident log must survive.");
				File.WriteAllText(backup, "Previous run must survive.");
				using (FileStream resident = File.Open(residentLog, FileMode.Open, FileAccess.ReadWrite, FileShare.Read))
				{
					string first = ToolboxStartupDiagnostics.WriteFailure(directory, "self-update initialization", CreateDeploymentException());
					string second = ToolboxStartupDiagnostics.WriteFailure(directory, "self-update promotion and launch", new IOException("Second failure"));
					Assert.NotEqual(first, second);
					Assert.StartsWith("Startup-" + Environment.ProcessId + "-", Path.GetFileName(first), StringComparison.Ordinal);
					string text = File.ReadAllText(first);
					Assert.Contains("[Critical] [UnrealToolbox.Program]", text, StringComparison.Ordinal);
					Assert.Contains("self-update initialization", text, StringComparison.Ordinal);
					Assert.Contains("Simulated staging access denied.", text, StringComparison.Ordinal);
					Assert.Contains(nameof(CreateDeploymentException), text, StringComparison.Ordinal);
					Assert.Equal("Previous run must survive.", File.ReadAllText(backup));
					Assert.Equal(4, Directory.GetFiles(directory).Length);
				}
				Assert.Equal("Resident log must survive.", File.ReadAllText(residentLog));
			}
			finally
			{
				Directory.Delete(directory, recursive: true);
			}
		}

		static Exception CreateDeploymentException()
		{
			try
			{
				throw new UnauthorizedAccessException("Simulated staging access denied.");
			}
			catch (UnauthorizedAccessException exception)
			{
				return new IOException("Unable to promote staging directory.", exception);
			}
		}

		sealed class CapturingLogger : ILogger, IDisposable
		{
			public bool Enabled { get; set; } = true;
			public object? State { get; private set; }
			public List<object> Scopes { get; } = new List<object>();
			public List<string> Messages { get; } = new List<string>();
			public bool Disposed { get; private set; }
			public Exception? Exception { get; private set; }
			public EventId EventId { get; private set; }
			public LogLevel Level { get; private set; }
			public string Text { get; private set; } = String.Empty;
			public int Count { get; private set; }

			public IDisposable? BeginScope<TState>(TState state) where TState : notnull
			{
				Scopes.Add(state);
				return null;
			}

			public bool IsEnabled(LogLevel logLevel) => Enabled;
			public void Dispose() => Disposed = true;

			public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
			{
				Count++;
				State = state;
				Exception = exception;
				EventId = eventId;
				Level = logLevel;
				Text = formatter(state, exception);
				Messages.Add(Text);
			}
		}
	}
}
