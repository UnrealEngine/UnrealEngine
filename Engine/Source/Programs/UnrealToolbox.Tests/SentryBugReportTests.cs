// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using Sentry;
using Sentry.Extensibility;
using Sentry.Protocol.Envelopes;
using Xunit;

namespace UnrealToolbox.Tests
{
	[Collection("Sentry")]
	public sealed class SentryBugReportTests
	{
		[Fact]
		public async Task SendsStandaloneFeedbackWithOnlyTheCurrentLogAndExistingDiagnostics()
		{
			byte[] logBytes = Encoding.UTF8.GetBytes("Current diagnostic log\nUnicode: \u96ea\n");
			using ReportFixture fixture = new ReportFixture(logBytes);
			TaskCompletionSource serialization = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			fixture.Transport.SerializationGate = serialization;
			using FileStream writer = new FileStream(fixture.LogPath, FileMode.Open, FileAccess.Write,
				FileShare.ReadWrite | FileShare.Delete);
			SentrySdk.ConfigureScope(scope =>
			{
				scope.AddAttachment(Encoding.UTF8.GetBytes("unrelated attachment"), "other.txt");
				scope.Contexts["unrelated"] = new Dictionary<string, object> { ["value"] = "unrelated-context-marker" };
			});
			BugReportRequest report = fixture.CreateReport();

			Assert.True(fixture.Scope.Sentry.CanReportBugs);
			string reference = await fixture.Scope.Sentry.SendAsync(report, CancellationToken.None);
			writer.SetLength(0);
			await writer.WriteAsync(Encoding.UTF8.GetBytes("The live log changed after capture."));
			await writer.FlushAsync();
			serialization.SetResult();
			await fixture.Scope.FlushAsync();

			IReadOnlyList<CapturedItem> envelope = Assert.Single(fixture.Transport.FeedbackEnvelopes);
			JsonElement payload = ReadFeedback(envelope);
			JsonElement feedback = payload.GetProperty("contexts").GetProperty("feedback");
			Assert.Equal(reference, payload.GetProperty("event_id").GetString());
			Assert.Equal(report.Description, feedback.GetProperty("message").GetString());
			Assert.False(feedback.TryGetProperty("associated_event_id", out _));
			Assert.False(feedback.TryGetProperty("contact_email", out _));
			Assert.False(feedback.TryGetProperty("name", out _));
			Assert.Equal(report.Diagnostics, payload.GetProperty("contexts").GetProperty("bug_report").GetProperty("diagnostics").GetString());
			Assert.DoesNotContain("unrelated-context-marker", payload.GetRawText(), StringComparison.Ordinal);
			Assert.DoesNotContain(envelope, item => item.Type == "event");
			CapturedItem attachment = Assert.Single(envelope.Where(item => item.Type == "attachment"));
			Assert.Equal("Log.txt", attachment.Header["filename"]);
			Assert.Equal("text/plain", attachment.Header["content_type"]);
			Assert.Equal(logBytes, attachment.Payload);
		}

		[Fact]
		public async Task FeedbackUsesTheExistingRequestAndExtraPolicyAfterProcessors()
		{
			using ReportFixture fixture = new ReportFixture(configure: options => options.AddEventProcessor(new FeedbackProcessor(sentryEvent =>
			{
				sentryEvent.Request = new SentryRequest { Url = "https://example.invalid/private", Data = "synthetic-credential-marker" };
				sentryEvent.Request.Headers["Authorization"] = "synthetic-credential-marker";
				sentryEvent.SetExtra("access_token", "synthetic-credential-marker");
			})));
			BugReportRequest report = fixture.CreateReport();

			await fixture.Scope.Sentry.SendAsync(report, CancellationToken.None);
			await fixture.Scope.FlushAsync();

			JsonElement payload = ReadFeedback(Assert.Single(fixture.Transport.FeedbackEnvelopes));
			Assert.DoesNotContain("synthetic-credential-marker", payload.GetRawText(), StringComparison.Ordinal);
			Assert.Equal(report.Description, payload.GetProperty("contexts").GetProperty("feedback").GetProperty("message").GetString());
		}

		[Theory]
		[InlineData(4096, true)]
		[InlineData(4097, false)]
		public async Task FinalFeedbackPolicyCountsUnicodeCodePointsAfterProcessors(int characters, bool accepted)
		{
			string message = String.Concat(Enumerable.Repeat("\U0001f41b", characters));
			using ReportFixture fixture = new ReportFixture(configure: options => options.AddEventProcessor(new FeedbackProcessor(sentryEvent =>
			{
				sentryEvent.Contexts.Feedback!.Message = message;
			})));
			if (accepted)
			{
				await fixture.Scope.Sentry.SendAsync(fixture.CreateReport(), CancellationToken.None);
				await fixture.Scope.FlushAsync();
				JsonElement payload = ReadFeedback(Assert.Single(fixture.Transport.FeedbackEnvelopes));
				Assert.Equal(message, payload.GetProperty("contexts").GetProperty("feedback").GetProperty("message").GetString());
			}
			else
			{
				await Assert.ThrowsAsync<InvalidOperationException>(() => fixture.Scope.Sentry.SendAsync(fixture.CreateReport(), CancellationToken.None));
				await fixture.Scope.FlushAsync();
				Assert.Empty(fixture.Transport.FeedbackEnvelopes);
			}
		}

		[Fact]
		public async Task MissingLogFailsBeforeFeedbackCapture()
		{
			using ReportFixture fixture = new ReportFixture();
			File.Delete(fixture.LogPath);

			await Assert.ThrowsAsync<FileNotFoundException>(() => fixture.Scope.Sentry.SendAsync(fixture.CreateReport(), CancellationToken.None));

			Assert.Equal(0, fixture.CaptureAttempts);
			Assert.Empty(fixture.Transport.FeedbackEnvelopes);
		}

		[Theory]
		[InlineData(0)]
		[InlineData(9)]
		public async Task EmptyOrOversizedLogFailsBeforeFeedbackCapture(int logLength)
		{
			using ReportFixture fixture = new ReportFixture(new byte[logLength], options => options.MaxAttachmentSize = 8);

			await Assert.ThrowsAsync<InvalidOperationException>(() => fixture.Scope.Sentry.SendAsync(fixture.CreateReport(), CancellationToken.None));

			Assert.Equal(0, fixture.CaptureAttempts);
			Assert.Empty(fixture.Transport.FeedbackEnvelopes);
		}

		[Fact]
		public async Task LogAtTheConfiguredAttachmentLimitIsIncluded()
		{
			byte[] logBytes = Encoding.UTF8.GetBytes("12345678");
			using ReportFixture fixture = new ReportFixture(logBytes, options => options.MaxAttachmentSize = logBytes.Length);

			await fixture.Scope.Sentry.SendAsync(fixture.CreateReport(), CancellationToken.None);
			await fixture.Scope.FlushAsync();

			CapturedItem attachment = Assert.Single(Assert.Single(fixture.Transport.FeedbackEnvelopes).Where(item => item.Type == "attachment"));
			Assert.Equal(logBytes, attachment.Payload);
		}

		[Fact]
		public async Task DisabledAndDisposedOwnersCannotAcceptReports()
		{
			using ReportFixture fixture = new ReportFixture();
			BugReportRequest report = fixture.CreateReport();
			Assert.False(ToolboxSentry.Disabled.CanReportBugs);
			await Assert.ThrowsAsync<InvalidOperationException>(() => ToolboxSentry.Disabled.SendAsync(report, CancellationToken.None));
			fixture.Scope.Dispose();

			Assert.False(fixture.Scope.Sentry.CanReportBugs);
			await Assert.ThrowsAsync<InvalidOperationException>(() => fixture.Scope.Sentry.SendAsync(report, CancellationToken.None));
			Assert.Equal(0, fixture.CaptureAttempts);
			Assert.Empty(fixture.Transport.FeedbackEnvelopes);
		}

		[Fact]
		public async Task DryRunOwnerDoesNotAcceptAReportOrReadItsLog()
		{
			SentryOptions dryRun = ToolboxSentry.CreateOptions(new SentryDeploySettings
			{
				Enabled = true,
				Dsn = "https://test-key@sentry.invalid/1",
				DryRun = true,
			}, "test", "test-version", true, false)!;
			using SentryTestScope scope = new SentryTestScope(configure: options => options.Transport = dryRun.Transport);
			BugReportRequest report = new BugReportRequest("Test report", "missing-report-log.txt", "test diagnostics");

			Assert.False(scope.Sentry.CanReportBugs);
			InvalidOperationException exception = await Assert.ThrowsAsync<InvalidOperationException>(() => scope.Sentry.SendAsync(report, CancellationToken.None));
			Assert.Contains("dry-run", exception.Message, StringComparison.Ordinal);
		}

		[Fact]
		public async Task CancellationBeforeCaptureDoesNotQueueFeedback()
		{
			using ReportFixture fixture = new ReportFixture();
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			cancellation.Cancel();

			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => fixture.Scope.Sentry.SendAsync(fixture.CreateReport(), cancellation.Token));

			Assert.Equal(0, fixture.CaptureAttempts);
			Assert.Empty(fixture.Transport.FeedbackEnvelopes);
		}

		[Fact]
		public async Task CancellationDuringCaptureDoesNotDiscardTheAcceptedReference()
		{
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			using ReportFixture fixture = new ReportFixture(configure: options => options.AddEventProcessor(new FeedbackProcessor(_ => cancellation.Cancel())));

			string reference = await fixture.Scope.Sentry.SendAsync(fixture.CreateReport(), cancellation.Token);
			await fixture.Scope.FlushAsync();

			Assert.True(cancellation.IsCancellationRequested);
			JsonElement payload = ReadFeedback(Assert.Single(fixture.Transport.FeedbackEnvelopes));
			Assert.Equal(reference, payload.GetProperty("event_id").GetString());
		}

		static JsonElement ReadFeedback(IReadOnlyList<CapturedItem> envelope)
		{
			using JsonDocument document = JsonDocument.Parse(Assert.Single(envelope.Where(item => item.Type == "feedback")).Payload);
			return document.RootElement.Clone();
		}

		sealed class ReportFixture : IDisposable
		{
			readonly DirectoryInfo _directory = Directory.CreateTempSubdirectory("UnrealToolbox-SentryReport-");
			int _captureAttempts;
			internal string LogPath { get; }
			internal FeedbackTransport Transport { get; } = new FeedbackTransport();
			internal SentryTestScope Scope { get; }
			internal int CaptureAttempts => Volatile.Read(ref _captureAttempts);

			internal ReportFixture(byte[]? logBytes = null, Action<SentryOptions>? configure = null)
			{
				LogPath = Path.Combine(_directory.FullName, "Log.txt");
				File.WriteAllBytes(LogPath, logBytes ?? Encoding.UTF8.GetBytes("Current log diagnostics\n"));
				Scope = new SentryTestScope(tracingEnabled: false, configure: options =>
				{
					options.Transport = Transport;
					options.AddEventProcessor(new FeedbackProcessor(_ => Interlocked.Increment(ref _captureAttempts)));
					configure?.Invoke(options);
				});
			}

			internal BugReportRequest CreateReport() => new BugReportRequest("The tool did not open.\nMore details.", LogPath, "AppVersion: test\nTelemetrySessionId: test-session");

			public void Dispose()
			{
				Transport.SerializationGate?.TrySetResult();
				Scope.Dispose();
				_directory.Delete(recursive: true);
			}
		}

		sealed class FeedbackProcessor : ISentryEventProcessor
		{
			readonly Action<SentryEvent> _process;

			internal FeedbackProcessor(Action<SentryEvent> process) => _process = process;

			public SentryEvent? Process(SentryEvent sentryEvent)
			{
				if (sentryEvent.Contexts.Feedback != null)
				{
					_process(sentryEvent);
				}
				return sentryEvent;
			}
		}

		sealed record CapturedItem(string? Type, IReadOnlyDictionary<string, object?> Header, byte[] Payload);

		sealed class FeedbackTransport : ITransport
		{
			readonly ConcurrentQueue<IReadOnlyList<CapturedItem>> _envelopes = new ConcurrentQueue<IReadOnlyList<CapturedItem>>();
			internal TaskCompletionSource? SerializationGate { get; set; }
			internal IReadOnlyList<IReadOnlyList<CapturedItem>> FeedbackEnvelopes => _envelopes.Where(items => items.Any(item => item.Type == "feedback")).ToArray();

			public async Task SendEnvelopeAsync(Envelope envelope, CancellationToken cancellationToken = default)
			{
				if (SerializationGate != null)
				{
					await SerializationGate.Task.WaitAsync(cancellationToken);
				}
				List<CapturedItem> items = new List<CapturedItem>();
				foreach (EnvelopeItem item in envelope.Items)
				{
					using MemoryStream stream = new MemoryStream();
					await item.Payload.SerializeAsync(stream, null, cancellationToken);
					items.Add(new CapturedItem(item.TryGetType(), new Dictionary<string, object?>(item.Header), stream.ToArray()));
				}
				_envelopes.Enqueue(items);
			}
		}
	}
}
