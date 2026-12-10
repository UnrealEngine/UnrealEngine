// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Net;
using System.Net.Http;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core.Telemetry;
using Microsoft.Extensions.Logging;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class TelemetryDataRouterTests
	{
		[Fact]
		public void FactoryFailsClosedForDataRouterWithoutInternalAudience()
		{
			using LoggerFactory loggerFactory = new LoggerFactory();
			bool createClientCalled = false;
			TelemetryDeploySettings settings = new TelemetryDeploySettings
			{
				Enabled = true,
				Audience = "licensee",
				EndpointUrl = "https://telemetry.example.invalid/",
			};

			IToolboxTelemetry telemetry = ToolboxTelemetryFactory.Create(settings, loggerFactory, endpoint =>
			{
				createClientCalled = true;
				return new FakeDataRouterClient();
			}, isLicenseeFacingBuild: () => false);

			Assert.IsType<NullToolboxTelemetry>(telemetry);
			Assert.False(createClientCalled);
		}

		[Fact]
		public void FactoryFailsClosedForDataRouterWithPlainHttpEndpoint()
		{
			using LoggerFactory loggerFactory = new LoggerFactory();
			bool createClientCalled = false;
			TelemetryDeploySettings settings = new TelemetryDeploySettings
			{
				Enabled = true,
				Audience = "internal",
				EndpointUrl = "http://telemetry.example.invalid/",
			};

			IToolboxTelemetry telemetry = ToolboxTelemetryFactory.Create(settings, loggerFactory, endpoint =>
			{
				createClientCalled = true;
				return new FakeDataRouterClient();
			}, isLicenseeFacingBuild: () => false);

			Assert.IsType<NullToolboxTelemetry>(telemetry);
			Assert.False(createClientCalled);
		}

		[Fact]
		public void FactoryFailsClosedForDataRouterInLicenseeFacingBuild()
		{
			using LoggerFactory loggerFactory = new LoggerFactory();
			bool createClientCalled = false;
			TelemetryDeploySettings settings = new TelemetryDeploySettings
			{
				Enabled = true,
				Audience = "internal",
				EndpointUrl = "https://telemetry.example.invalid/",
			};

			IToolboxTelemetry telemetry = ToolboxTelemetryFactory.Create(settings, loggerFactory, endpoint =>
			{
				createClientCalled = true;
				return new FakeDataRouterClient();
			}, isLicenseeFacingBuild: () => true);

			Assert.IsType<NullToolboxTelemetry>(telemetry);
			Assert.False(createClientCalled);
		}

		[Fact]
		public void FactoryFailsClosedForDataRouterWithoutValidEndpoint()
		{
			using LoggerFactory loggerFactory = new LoggerFactory();
			bool createClientCalled = false;
			TelemetryDeploySettings settings = new TelemetryDeploySettings
			{
				Enabled = true,
				Audience = "internal",
				EndpointUrl = "",
			};

			IToolboxTelemetry telemetry = ToolboxTelemetryFactory.Create(settings, loggerFactory, endpoint =>
			{
				createClientCalled = true;
				return new FakeDataRouterClient();
			}, isLicenseeFacingBuild: () => false);

			Assert.IsType<NullToolboxTelemetry>(telemetry);
			Assert.False(createClientCalled);
		}

		[Fact]
		public void FactoryFailsClosedForDataRouterWithNonHttpEndpoint()
		{
			using LoggerFactory loggerFactory = new LoggerFactory();
			bool createClientCalled = false;
			TelemetryDeploySettings settings = new TelemetryDeploySettings
			{
				Enabled = true,
				Audience = "internal",
				EndpointUrl = "file:///telemetry",
			};

			IToolboxTelemetry telemetry = ToolboxTelemetryFactory.Create(settings, loggerFactory, endpoint =>
			{
				createClientCalled = true;
				return new FakeDataRouterClient();
			}, isLicenseeFacingBuild: () => false);

			Assert.IsType<NullToolboxTelemetry>(telemetry);
			Assert.False(createClientCalled);
		}

		[Fact]
		public async Task FactoryCreatesDataRouterTelemetryForInternalAudienceAndEndpoint()
		{
			using LoggerFactory loggerFactory = new LoggerFactory();
			Uri? capturedEndpoint = null;
			TelemetryDeploySettings settings = new TelemetryDeploySettings
			{
				Enabled = true,
				Audience = "internal",
				EndpointUrl = "https://telemetry.example.invalid/",
			};

			IToolboxTelemetry telemetry = ToolboxTelemetryFactory.Create(settings, loggerFactory, endpoint =>
			{
				capturedEndpoint = endpoint;
				return new FakeDataRouterClient();
			}, isLicenseeFacingBuild: () => false);

			Assert.IsType<DataRouterToolboxTelemetry>(telemetry);
			Assert.Equal(new Uri("https://telemetry.example.invalid/"), capturedEndpoint);
			await telemetry.DisposeAsync();
		}

		[Fact]
		public void FactoryFailsClosedWhenDataRouterClientCreationFails()
		{
			using LoggerFactory loggerFactory = new LoggerFactory();
			TelemetryDeploySettings settings = new TelemetryDeploySettings
			{
				Enabled = true,
				Audience = "internal",
				EndpointUrl = "https://telemetry.example.invalid/",
			};

			IToolboxTelemetry telemetry = ToolboxTelemetryFactory.Create(settings, loggerFactory, endpoint => throw new InvalidOperationException("client failure"), isLicenseeFacingBuild: () => false);

			Assert.IsType<NullToolboxTelemetry>(telemetry);
		}

		[Fact]
		public void DataRouterEventUsesDocumentedEventStreamUploadType()
		{
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder("session-1", "1.2.3", "internal");
			ToolboxDataRouterEvent dataRouterEvent = new ToolboxDataRouterEvent(builder.Create(ToolboxTelemetryEventNames.AppProcessStarted));
			string urlParameters = dataRouterEvent.GetUrlParameters();

			Assert.Contains("AppID=UnrealToolbox", urlParameters, StringComparison.Ordinal);
			Assert.Contains("UploadType=eteventstream", urlParameters, StringComparison.Ordinal);
			Assert.Contains("SessionID=session-1", urlParameters, StringComparison.Ordinal);
			Assert.DoesNotContain("UserID=", urlParameters, StringComparison.Ordinal);
		}

		[Fact]
		public void DataRouterEventUsesSingleDataRouterEventNameField()
		{
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder("session-1", "1.2.3", "internal");
			ToolboxDataRouterEvent dataRouterEvent = new ToolboxDataRouterEvent(builder.Create(ToolboxTelemetryEventNames.AppProcessStarted));
			string eventJson = JsonSerializer.Serialize(dataRouterEvent);

			Assert.Contains("\"EventName\"", eventJson, StringComparison.Ordinal);
			Assert.DoesNotContain("\"eventName\"", eventJson, StringComparison.Ordinal);
		}

		[Fact]
		public async Task DataRouterTelemetryFlushSendsRedactedPayload()
		{
			using LoggerFactory loggerFactory = new LoggerFactory();
			FakeDataRouterClient client = new FakeDataRouterClient();
			DataRouterToolboxTelemetry telemetry = new DataRouterToolboxTelemetry("session-1", client, maxQueueLength: 10, loggerFactory.CreateLogger<DataRouterToolboxTelemetry>(), startBackgroundSender: false);
			ToolboxTelemetryEvent telemetryEvent = new ToolboxTelemetryEvent(
				ToolboxTelemetryEventNames.ToolInstallCompleted,
				ToolboxTelemetrySchema.SchemaVersion,
				"session-1",
				"C:\\Users\\someone\\build",
				"https://example.invalid/channel",
				DateTimeOffset.UtcNow,
				new Dictionary<string, object?>
				{
					["toolId"] = "unreal-toolbox",
					["deploymentId"] = "C:\\Users\\someone\\tool",
					["rawException"] = "System.Exception: token=secret",
					["durationMs"] = 123,
					["success"] = false,
					["errorKind"] = ToolboxTelemetryErrorKind.Io,
					["failureStage"] = ToolboxTelemetryFailureStage.StatePersistence,
					["failureStageDetails"] = "C:\\Users\\someone\\tool",
				});

			telemetry.Record(telemetryEvent);
			await telemetry.FlushAsync(TimeSpan.FromSeconds(1), CancellationToken.None);

			IReadOnlyList<ToolboxTelemetryEvent> sentEvents = Assert.Single(client.SentBatches);
			ToolboxTelemetryEvent sentEvent = Assert.Single(sentEvents);
			Assert.Equal("unknown", sentEvent.AppVersion);
			Assert.Equal("unknown", sentEvent.BuildChannel);
			Assert.Equal("unreal-toolbox", sentEvent.Properties["toolId"]);
			Assert.Equal(123, sentEvent.Properties["durationMs"]);
			Assert.False(sentEvent.Properties.ContainsKey("deploymentId"));
			Assert.False(sentEvent.Properties.ContainsKey("rawException"));
			Assert.Equal("io", sentEvent.Properties["errorKind"]);
			Assert.Equal("statePersistence", sentEvent.Properties["failureStage"]);
			Assert.False(sentEvent.Properties.ContainsKey("failureStageDetails"));

			string eventJson = JsonSerializer.Serialize(new ToolboxDataRouterEvent(sentEvent));
			using JsonDocument document = JsonDocument.Parse(eventJson);
			Assert.Equal(ToolboxTelemetrySchema.SchemaVersion, document.RootElement.GetProperty("schemaVersion").GetInt32());
			JsonElement properties = document.RootElement.GetProperty("properties");
			Assert.Equal("statePersistence", properties.GetProperty("failureStage").GetString());
			Assert.Equal("io", properties.GetProperty("errorKind").GetString());
			Assert.False(properties.GetProperty("success").GetBoolean());
			Assert.DoesNotContain("someone", eventJson, StringComparison.Ordinal);
			Assert.DoesNotContain("token=secret", eventJson, StringComparison.Ordinal);
		}

		[Fact]
		public async Task DataRouterTelemetryDropsOldestWhenQueueIsFull()
		{
			ListLoggerProvider loggerProvider = new ListLoggerProvider();
			using LoggerFactory loggerFactory = new LoggerFactory(new[] { loggerProvider });
			FakeDataRouterClient client = new FakeDataRouterClient();
			DataRouterToolboxTelemetry telemetry = new DataRouterToolboxTelemetry("session-1", client, maxQueueLength: 2, loggerFactory.CreateLogger<DataRouterToolboxTelemetry>(), startBackgroundSender: false);
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder("session-1", "1.2.3", "internal");

			telemetry.Record(builder.Create(ToolboxTelemetryEventNames.AppProcessStarted, new Dictionary<string, object?> { ["durationMs"] = 1 }));
			telemetry.Record(builder.Create(ToolboxTelemetryEventNames.AppStartupCompleted, new Dictionary<string, object?> { ["durationMs"] = 2 }));
			telemetry.Record(builder.Create(ToolboxTelemetryEventNames.AppClosed, new Dictionary<string, object?> { ["durationMs"] = 3 }));
			await telemetry.FlushAsync(TimeSpan.FromSeconds(1), CancellationToken.None);

			IReadOnlyList<ToolboxTelemetryEvent> sentEvents = Assert.Single(client.SentBatches);
			Assert.Equal(1, telemetry.DroppedEventCount);
			Assert.Equal(2, sentEvents.Count);
			Assert.Equal(ToolboxTelemetryEventNames.AppStartupCompleted, sentEvents[0].EventName);
			Assert.Equal(ToolboxTelemetryEventNames.AppClosed, sentEvents[1].EventName);
			Assert.Equal(1L, sentEvents[0].Properties["droppedEventCount"]);
			Assert.Contains(loggerProvider.Messages, message => message.Contains("Dropped 1 telemetry events", StringComparison.Ordinal));
		}

		[Fact]
		public async Task DataRouterTelemetryFlushFailureDoesNotThrow()
		{
			ListLoggerProvider loggerProvider = new ListLoggerProvider();
			using LoggerFactory loggerFactory = new LoggerFactory(new[] { loggerProvider });
			FakeDataRouterClient client = new FakeDataRouterClient { ThrowOnSend = true };
			DataRouterToolboxTelemetry telemetry = new DataRouterToolboxTelemetry("session-1", client, maxQueueLength: 10, loggerFactory.CreateLogger<DataRouterToolboxTelemetry>(), startBackgroundSender: false);
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder("session-1", "1.2.3", "internal");

			telemetry.Record(builder.Create(ToolboxTelemetryEventNames.AppProcessStarted));
			await telemetry.FlushAsync(TimeSpan.FromSeconds(1), CancellationToken.None);

			Assert.Contains(loggerProvider.Messages, message => message.Contains("Failed to send telemetry events", StringComparison.Ordinal));
		}

		[Fact]
		public async Task DataRouterTelemetryRetriesFailedBatchAndReportsDeliveryFailure()
		{
			using LoggerFactory loggerFactory = new LoggerFactory();
			FakeDataRouterClient client = new FakeDataRouterClient { ThrowOnSend = true };
			DataRouterToolboxTelemetry telemetry = new DataRouterToolboxTelemetry("session-1", client, maxQueueLength: 10, loggerFactory.CreateLogger<DataRouterToolboxTelemetry>(), startBackgroundSender: false);
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder("session-1", "1.2.3", "internal");
			telemetry.Record(builder.Create(ToolboxTelemetryEventNames.AppProcessStarted));

			await telemetry.FlushAsync(TimeSpan.FromSeconds(1), CancellationToken.None);
			Assert.Empty(client.SentBatches);
			client.ThrowOnSend = false;
			await telemetry.FlushAsync(TimeSpan.FromSeconds(1), CancellationToken.None);

			IReadOnlyList<ToolboxTelemetryEvent> events = Assert.Single(client.SentBatches);
			ToolboxTelemetryEvent recoveredEvent = Assert.Single(events);
			Assert.Equal(ToolboxTelemetryEventNames.AppProcessStarted, recoveredEvent.EventName);
			Assert.Equal(1L, recoveredEvent.Properties["deliveryFailureCount"]);

			telemetry.Record(builder.Create(ToolboxTelemetryEventNames.AppClosed));
			await telemetry.FlushAsync(TimeSpan.FromSeconds(1), CancellationToken.None);

			Assert.Equal(2, client.SentBatches.Count);
			ToolboxTelemetryEvent nextEvent = Assert.Single(client.SentBatches[1]);
			Assert.False(nextEvent.Properties.ContainsKey("deliveryFailureCount"));
			Assert.False(nextEvent.Properties.ContainsKey("droppedEventCount"));
		}

		[Fact]
		public async Task DataRouterTelemetryRetriesCanceledBatchWithoutReportingDeliveryFailure()
		{
			using LoggerFactory loggerFactory = new LoggerFactory();
			BlockingFailureDataRouterClient client = new BlockingFailureDataRouterClient();
			DataRouterToolboxTelemetry telemetry = new DataRouterToolboxTelemetry("session-1", client, maxQueueLength: 10, loggerFactory.CreateLogger<DataRouterToolboxTelemetry>(), startBackgroundSender: false);
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder("session-1", "1.2.3", "internal");
			using CancellationTokenSource cancellationSource = new CancellationTokenSource();
			telemetry.Record(builder.Create(ToolboxTelemetryEventNames.AppProcessStarted));

			Task canceledFlush = telemetry.FlushAsync(TimeSpan.FromSeconds(5), cancellationSource.Token);
			await client.FirstSendStarted.Task.WaitAsync(TimeSpan.FromSeconds(1));
			await cancellationSource.CancelAsync();
			await canceledFlush;
			Assert.Empty(client.SentBatches);

			await telemetry.FlushAsync(TimeSpan.FromSeconds(1), CancellationToken.None);

			IReadOnlyList<ToolboxTelemetryEvent> events = Assert.Single(client.SentBatches);
			ToolboxTelemetryEvent recoveredEvent = Assert.Single(events);
			Assert.Equal(ToolboxTelemetryEventNames.AppProcessStarted, recoveredEvent.EventName);
			Assert.Equal(0, telemetry.DroppedEventCount);
			Assert.False(recoveredEvent.Properties.ContainsKey("deliveryFailureCount"));
		}

		[Fact]
		public async Task DataRouterTelemetryDoesNotRetryCanceledBatchAfterUncancelableFlushStarts()
		{
			using LoggerFactory loggerFactory = new LoggerFactory();
			FakeDataRouterTelemetryService telemetryService = new FakeDataRouterTelemetryService();
			using ToolboxDataRouterClient client = new ToolboxDataRouterClient(telemetryService);
			DataRouterToolboxTelemetry telemetry = new DataRouterToolboxTelemetry("session-1", client, maxQueueLength: 10, loggerFactory.CreateLogger<DataRouterToolboxTelemetry>(), startBackgroundSender: false);
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder("session-1", "1.2.3", "internal");
			using CancellationTokenSource cancellationSource = new CancellationTokenSource();
			telemetry.Record(builder.Create(ToolboxTelemetryEventNames.AppProcessStarted));

			Task canceledFlush = telemetry.FlushAsync(TimeSpan.FromSeconds(5), cancellationSource.Token);
			await telemetryService.FlushStarted.Task.WaitAsync(TimeSpan.FromSeconds(1));
			await cancellationSource.CancelAsync();
			await canceledFlush;
			Assert.Equal(1, telemetryService.RecordedEventCount);
			Assert.Equal(1, telemetryService.FlushCount);

			telemetryService.CompleteFlush();
			await telemetry.FlushAsync(TimeSpan.FromSeconds(1), CancellationToken.None);

			Assert.Equal(1, telemetryService.RecordedEventCount);
			Assert.Equal(1, telemetryService.FlushCount);
			Assert.Equal(0, telemetry.DroppedEventCount);
		}

		[Fact]
		public async Task DataRouterTelemetryRetriesAndReportsFlushFailureAfterCanceledWait()
		{
			ListLoggerProvider loggerProvider = new ListLoggerProvider();
			using LoggerFactory loggerFactory = new LoggerFactory(new[] { loggerProvider });
			FakeDataRouterTelemetryService telemetryService = new FakeDataRouterTelemetryService();
			using ToolboxDataRouterClient client = new ToolboxDataRouterClient(telemetryService);
			DataRouterToolboxTelemetry telemetry = new DataRouterToolboxTelemetry("session-1", client, maxQueueLength: 10, loggerFactory.CreateLogger<DataRouterToolboxTelemetry>(), startBackgroundSender: false);
			TaskCompletionSource deferredFailureObserved = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			client.DeferredFlushFailed += (_, _) => deferredFailureObserved.TrySetResult();
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder("session-1", "1.2.3", "internal");
			using CancellationTokenSource cancellationSource = new CancellationTokenSource();
			telemetry.Record(builder.Create(ToolboxTelemetryEventNames.AppProcessStarted));

			Task canceledFlush = telemetry.FlushAsync(TimeSpan.FromSeconds(5), cancellationSource.Token);
			await telemetryService.FlushStarted.Task.WaitAsync(TimeSpan.FromSeconds(1));
			await cancellationSource.CancelAsync();
			await canceledFlush;
			Assert.Equal(1, telemetryService.RecordedEventCount);

			telemetryService.FailFlush(new HttpRequestException("late transport failure"));
			await deferredFailureObserved.Task.WaitAsync(TimeSpan.FromSeconds(1));
			telemetryService.CompleteFlush();
			await telemetry.FlushAsync(TimeSpan.FromSeconds(1), CancellationToken.None);

			Assert.Equal(2, telemetryService.RecordedEventCount);
			Assert.Equal(2, telemetryService.FlushCount);
			ToolboxDataRouterEvent recoveredEvent = telemetryService.RecordedEvents[1];
			Assert.Equal(ToolboxTelemetryEventNames.AppProcessStarted, recoveredEvent.EventName);
			Assert.Equal(1L, recoveredEvent.Properties["deliveryFailureCount"]);
			Assert.Contains(loggerProvider.Messages, message => message.Contains("after the flush wait was cancelled", StringComparison.Ordinal));
		}

		[Fact]
		public async Task DataRouterTelemetryDoesNotReplayReportedHealthCountersAfterDeferredFailure()
		{
			using LoggerFactory loggerFactory = new LoggerFactory();
			FakeDataRouterTelemetryService telemetryService = new FakeDataRouterTelemetryService();
			using ToolboxDataRouterClient client = new ToolboxDataRouterClient(telemetryService);
			DataRouterToolboxTelemetry telemetry = new DataRouterToolboxTelemetry("session-1", client, maxQueueLength: 1, loggerFactory.CreateLogger<DataRouterToolboxTelemetry>(), startBackgroundSender: false);
			TaskCompletionSource deferredFailureObserved = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			client.DeferredFlushFailed += (_, _) => deferredFailureObserved.TrySetResult();
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder("session-1", "1.2.3", "internal");
			using CancellationTokenSource cancellationSource = new CancellationTokenSource();
			telemetry.Record(builder.Create(ToolboxTelemetryEventNames.AppProcessStarted));
			telemetry.Record(builder.Create(ToolboxTelemetryEventNames.AppStartupCompleted));

			Task canceledFlush = telemetry.FlushAsync(TimeSpan.FromSeconds(5), cancellationSource.Token);
			await telemetryService.FlushStarted.Task.WaitAsync(TimeSpan.FromSeconds(1));
			Assert.Equal(1L, telemetryService.RecordedEvents[0].Properties["droppedEventCount"]);
			await cancellationSource.CancelAsync();
			await canceledFlush;

			telemetryService.FailFlush(new HttpRequestException("late transport failure"));
			await deferredFailureObserved.Task.WaitAsync(TimeSpan.FromSeconds(1));
			telemetryService.CompleteFlush();
			await telemetry.FlushAsync(TimeSpan.FromSeconds(1), CancellationToken.None);

			ToolboxDataRouterEvent recoveredEvent = telemetryService.RecordedEvents[1];
			Assert.Equal(1L, recoveredEvent.Properties["deliveryFailureCount"]);
			Assert.False(recoveredEvent.Properties.ContainsKey("droppedEventCount"));
		}

		[Fact]
		public async Task DataRouterClientContinuesDeferredFailureNotificationsWhenSubscriberThrows()
		{
			FakeDataRouterTelemetryService telemetryService = new FakeDataRouterTelemetryService();
			ToolboxDataRouterClient client = new ToolboxDataRouterClient(telemetryService);
			TaskCompletionSource deferredFailureObserved = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			client.DeferredFlushFailed += (_, _) => throw new InvalidOperationException("subscriber failure");
			client.DeferredFlushFailed += (_, _) => deferredFailureObserved.TrySetResult();
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder("session-1", "1.2.3", "internal");
			using CancellationTokenSource cancellationSource = new CancellationTokenSource();

			Task canceledSend = client.SendAsync(new[] { builder.Create(ToolboxTelemetryEventNames.AppProcessStarted) }, cancellationSource.Token);
			await telemetryService.FlushStarted.Task.WaitAsync(TimeSpan.FromSeconds(1));
			await cancellationSource.CancelAsync();
			await canceledSend;

			telemetryService.FailFlush(new HttpRequestException("late transport failure"));
			await deferredFailureObserved.Task.WaitAsync(TimeSpan.FromSeconds(1));
			client.Dispose();

			Assert.True(telemetryService.Disposed);
		}

		[Fact]
		public async Task DataRouterTelemetryRetriesAndReportsTimedOutFlushAfterCanceledWait()
		{
			using LoggerFactory loggerFactory = new LoggerFactory();
			FakeDataRouterTelemetryService telemetryService = new FakeDataRouterTelemetryService();
			using ToolboxDataRouterClient client = new ToolboxDataRouterClient(telemetryService);
			DataRouterToolboxTelemetry telemetry = new DataRouterToolboxTelemetry("session-1", client, maxQueueLength: 10, loggerFactory.CreateLogger<DataRouterToolboxTelemetry>(), startBackgroundSender: false);
			TaskCompletionSource deferredFailureObserved = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			client.DeferredFlushFailed += (_, exception) =>
			{
				if (exception is TimeoutException)
				{
					deferredFailureObserved.TrySetResult();
				}
			};
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder("session-1", "1.2.3", "internal");
			using CancellationTokenSource cancellationSource = new CancellationTokenSource();
			telemetry.Record(builder.Create(ToolboxTelemetryEventNames.AppProcessStarted));

			Task canceledFlush = telemetry.FlushAsync(TimeSpan.FromSeconds(5), cancellationSource.Token);
			await telemetryService.FlushStarted.Task.WaitAsync(TimeSpan.FromSeconds(1));
			await cancellationSource.CancelAsync();
			await canceledFlush;

			telemetryService.CancelFlush();
			await deferredFailureObserved.Task.WaitAsync(TimeSpan.FromSeconds(1));
			telemetryService.CompleteFlush();
			await telemetry.FlushAsync(TimeSpan.FromSeconds(1), CancellationToken.None);

			Assert.Equal(2, telemetryService.RecordedEventCount);
			Assert.Equal(2, telemetryService.FlushCount);
			Assert.Equal(1L, telemetryService.RecordedEvents[1].Properties["deliveryFailureCount"]);
		}

		[Fact]
		public async Task DataRouterTelemetryBackgroundSenderSurvivesTransportTimeout()
		{
			using LoggerFactory loggerFactory = new LoggerFactory();
			FakeDataRouterTelemetryService telemetryService = new FakeDataRouterTelemetryService();
			ToolboxDataRouterClient client = new ToolboxDataRouterClient(telemetryService);
			await using DataRouterToolboxTelemetry telemetry = new DataRouterToolboxTelemetry("session-1", client, maxQueueLength: 10, loggerFactory.CreateLogger<DataRouterToolboxTelemetry>(), startBackgroundSender: true);
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder("session-1", "1.2.3", "internal");
			telemetry.Record(builder.Create(ToolboxTelemetryEventNames.AppProcessStarted));
			await telemetryService.FlushStarted.Task.WaitAsync(TimeSpan.FromSeconds(1));

			telemetryService.CancelFlush();
			telemetryService.CompleteFlush();
			telemetry.Record(builder.Create(ToolboxTelemetryEventNames.AppClosed));
			await telemetryService.SecondFlushStarted.Task.WaitAsync(TimeSpan.FromSeconds(1));

			Assert.Equal(3, telemetryService.RecordedEventCount);
			Assert.Equal(2, telemetryService.FlushCount);
			Assert.Equal(ToolboxTelemetryEventNames.AppProcessStarted, telemetryService.RecordedEvents[1].EventName);
			Assert.Equal(1L, telemetryService.RecordedEvents[1].Properties["deliveryFailureCount"]);
			Assert.Equal(ToolboxTelemetryEventNames.AppClosed, telemetryService.RecordedEvents[2].EventName);
		}

		[Fact]
		public async Task DataRouterTelemetryIgnoresDeferredFlushFailureAfterDisposal()
		{
			using LoggerFactory loggerFactory = new LoggerFactory();
			FakeDataRouterTelemetryService telemetryService = new FakeDataRouterTelemetryService();
			ToolboxDataRouterClient client = new ToolboxDataRouterClient(telemetryService);
			DataRouterToolboxTelemetry telemetry = new DataRouterToolboxTelemetry("session-1", client, maxQueueLength: 10, loggerFactory.CreateLogger<DataRouterToolboxTelemetry>(), startBackgroundSender: true);
			bool deferredFailureInvoked = false;
			client.DeferredFlushFailed += (_, _) => deferredFailureInvoked = true;
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder("session-1", "1.2.3", "internal");
			telemetry.Record(builder.Create(ToolboxTelemetryEventNames.AppProcessStarted));
			await telemetryService.FlushStarted.Task.WaitAsync(TimeSpan.FromSeconds(1));

			await telemetry.DisposeAsync();
			Assert.False(telemetryService.Disposed);

			telemetryService.FailFlush(new HttpRequestException("late transport failure"));
			await telemetryService.DisposedSignal.Task.WaitAsync(TimeSpan.FromSeconds(1));

			Assert.False(deferredFailureInvoked);
			Assert.Equal(1, telemetryService.RecordedEventCount);
			Assert.Equal(1, telemetryService.FlushCount);
		}

		[Fact]
		public async Task DataRouterTelemetryPreservesOrderingWhenEventsArriveDuringFailedSend()
		{
			using LoggerFactory loggerFactory = new LoggerFactory();
			BlockingFailureDataRouterClient client = new BlockingFailureDataRouterClient();
			DataRouterToolboxTelemetry telemetry = new DataRouterToolboxTelemetry("session-1", client, maxQueueLength: 2, loggerFactory.CreateLogger<DataRouterToolboxTelemetry>(), startBackgroundSender: false);
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder("session-1", "1.2.3", "internal");
			telemetry.Record(builder.Create(ToolboxTelemetryEventNames.AppProcessStarted));
			telemetry.Record(builder.Create(ToolboxTelemetryEventNames.AppStartupCompleted));

			Task firstFlush = telemetry.FlushAsync(TimeSpan.FromSeconds(5), CancellationToken.None);
			await client.FirstSendStarted.Task.WaitAsync(TimeSpan.FromSeconds(1));
			telemetry.Record(builder.Create(ToolboxTelemetryEventNames.AppClosed));
			client.AllowFailure.TrySetResult();
			await firstFlush;
			await telemetry.FlushAsync(TimeSpan.FromSeconds(1), CancellationToken.None);

			IReadOnlyList<ToolboxTelemetryEvent> events = Assert.Single(client.SentBatches);
			Assert.Equal(ToolboxTelemetryEventNames.AppStartupCompleted, events[0].EventName);
			Assert.Equal(ToolboxTelemetryEventNames.AppClosed, events[1].EventName);
			Assert.Equal(1L, events[0].Properties["deliveryFailureCount"]);
			Assert.Equal(1L, events[0].Properties["droppedEventCount"]);
		}

		[Fact]
		public async Task DataRouterClientReportsActualUnsuccessfulHttpResponses()
		{
			RecordingHttpMessageHandler handler = new RecordingHttpMessageHandler { PostStatusCode = HttpStatusCode.ServiceUnavailable };
			using ToolboxDataRouterClient client = new ToolboxDataRouterClient(handler, new Uri("https://telemetry.example.invalid/data"));
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder("session-1", "1.2.3", "internal");

			HttpRequestException failure = await Assert.ThrowsAsync<HttpRequestException>(() => client.SendAsync(new[] { builder.Create(ToolboxTelemetryEventNames.AppProcessStarted) }, CancellationToken.None));

			Assert.Equal(HttpStatusCode.ServiceUnavailable, failure.StatusCode);
			Assert.Equal(1, handler.PostCount);
		}

		[Fact]
		public async Task DataRouterClientReportsActualTransportExceptions()
		{
			RecordingHttpMessageHandler handler = new RecordingHttpMessageHandler { ThrowOnPost = true };
			using ToolboxDataRouterClient client = new ToolboxDataRouterClient(handler, new Uri("https://telemetry.example.invalid/data"));
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder("session-1", "1.2.3", "internal");

			await Assert.ThrowsAsync<HttpRequestException>(() => client.SendAsync(new[] { builder.Create(ToolboxTelemetryEventNames.AppProcessStarted) }, CancellationToken.None));

			Assert.Equal(1, handler.PostCount);
		}

		[Fact]
		public async Task DataRouterClientReportsCanceledTransportAsTimeout()
		{
			RecordingHttpMessageHandler handler = new RecordingHttpMessageHandler { CancelOnPost = true };
			using ToolboxDataRouterClient client = new ToolboxDataRouterClient(handler, new Uri("https://telemetry.example.invalid/data"));
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder("session-1", "1.2.3", "internal");

			await Assert.ThrowsAsync<TimeoutException>(() => client.SendAsync(new[] { builder.Create(ToolboxTelemetryEventNames.AppProcessStarted) }, CancellationToken.None));

			Assert.Equal(1, handler.PostCount);
		}

		[Fact]
		public async Task DataRouterClientAcceptsSuccessfulHttpResponses()
		{
			RecordingHttpMessageHandler handler = new RecordingHttpMessageHandler { PostStatusCode = HttpStatusCode.OK };
			using ToolboxDataRouterClient client = new ToolboxDataRouterClient(handler, new Uri("https://telemetry.example.invalid/data"));
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder("session-1", "1.2.3", "internal");

			await client.SendAsync(new[] { builder.Create(ToolboxTelemetryEventNames.AppProcessStarted) }, CancellationToken.None);

			Assert.Equal(1, handler.PostCount);
		}

		[Fact]
		public async Task DataRouterClientDoesNotRecordEventsWhenCanceledBeforeHandoff()
		{
			FakeDataRouterTelemetryService telemetryService = new FakeDataRouterTelemetryService();
			using ToolboxDataRouterClient client = new ToolboxDataRouterClient(telemetryService);
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder("session-1", "1.2.3", "internal");
			using CancellationTokenSource cancellationSource = new CancellationTokenSource();
			await cancellationSource.CancelAsync();

			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => client.SendAsync(new[] { builder.Create(ToolboxTelemetryEventNames.AppProcessStarted) }, cancellationSource.Token));

			Assert.Equal(0, telemetryService.RecordedEventCount);
			Assert.Equal(0, telemetryService.FlushCount);
		}

		[Fact]
		public async Task DataRouterClientDefersDisposeUntilCanceledFlushCompletes()
		{
			FakeDataRouterTelemetryService telemetryService = new FakeDataRouterTelemetryService();
			ToolboxDataRouterClient client = new ToolboxDataRouterClient(telemetryService);
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder("session-1", "1.2.3", "internal");
			using CancellationTokenSource cancellationSource = new CancellationTokenSource();

			Task sendTask = client.SendAsync(new[] { builder.Create(ToolboxTelemetryEventNames.AppProcessStarted) }, cancellationSource.Token);
			await telemetryService.FlushStarted.Task.WaitAsync(TimeSpan.FromSeconds(1));

			cancellationSource.Cancel();
			await sendTask;

			client.Dispose();
			Assert.False(telemetryService.Disposed);

			telemetryService.CompleteFlush();
			await telemetryService.DisposedSignal.Task.WaitAsync(TimeSpan.FromSeconds(1));
			Assert.True(telemetryService.Disposed);
		}

		sealed class ListLoggerProvider : ILoggerProvider
		{
			public List<string> Messages { get; } = new List<string>();

			public ILogger CreateLogger(string categoryName)
			{
				return new ListLogger(Messages);
			}

			public void Dispose()
			{
			}
		}

		sealed class ListLogger : ILogger
		{
			readonly List<string> _messages;

			public ListLogger(List<string> messages)
			{
				_messages = messages;
			}

			public IDisposable? BeginScope<TState>(TState state) where TState : notnull
			{
				return null;
			}

			public bool IsEnabled(LogLevel logLevel)
			{
				return true;
			}

			public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
			{
				_messages.Add(formatter(state, exception));
			}
		}

		sealed class FakeDataRouterClient : IToolboxTelemetrySender
		{
			public List<IReadOnlyList<ToolboxTelemetryEvent>> SentBatches { get; } = new List<IReadOnlyList<ToolboxTelemetryEvent>>();
			public bool ThrowOnSend { get; set; }

			public Task SendAsync(IReadOnlyList<ToolboxTelemetryEvent> events, CancellationToken cancellationToken)
			{
				if (ThrowOnSend)
				{
					throw new InvalidOperationException("send failure");
				}

				SentBatches.Add(events);
				return Task.CompletedTask;
			}

			public void Dispose()
			{
			}
		}

		sealed class BlockingFailureDataRouterClient : IToolboxTelemetrySender
		{
			int _sendCount;

			public TaskCompletionSource FirstSendStarted { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			public TaskCompletionSource AllowFailure { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			public List<IReadOnlyList<ToolboxTelemetryEvent>> SentBatches { get; } = new List<IReadOnlyList<ToolboxTelemetryEvent>>();

			public async Task SendAsync(IReadOnlyList<ToolboxTelemetryEvent> events, CancellationToken cancellationToken)
			{
				if (Interlocked.Increment(ref _sendCount) == 1)
				{
					FirstSendStarted.TrySetResult();
					await AllowFailure.Task.WaitAsync(cancellationToken);
					throw new HttpRequestException("transport failure");
				}

				SentBatches.Add(events);
			}

			public void Dispose()
			{
			}
		}

		sealed class RecordingHttpMessageHandler : HttpMessageHandler
		{
			int _postCount;

			public HttpStatusCode PostStatusCode { get; set; } = HttpStatusCode.OK;
			public bool ThrowOnPost { get; set; }
			public bool CancelOnPost { get; set; }
			public int PostCount => Volatile.Read(ref _postCount);

			protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
			{
				if (request.Method == HttpMethod.Post)
				{
					Interlocked.Increment(ref _postCount);
					if (ThrowOnPost)
					{
						return Task.FromException<HttpResponseMessage>(new HttpRequestException("transport failure"));
					}
					if (CancelOnPost)
					{
						return Task.FromCanceled<HttpResponseMessage>(new CancellationToken(canceled: true));
					}

					return Task.FromResult(new HttpResponseMessage(PostStatusCode) { RequestMessage = request });
				}

				return Task.FromResult(new HttpResponseMessage(HttpStatusCode.OK) { RequestMessage = request });
			}
		}

		sealed class FakeDataRouterTelemetryService : IToolboxDataRouterTelemetryService
		{
			TaskCompletionSource _flushCompleted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int _recordedEventCount;
			int _flushCount;

			public TaskCompletionSource FlushStarted { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			public TaskCompletionSource SecondFlushStarted { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			public TaskCompletionSource DisposedSignal { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			public bool Disposed { get; private set; }
			public int RecordedEventCount => Volatile.Read(ref _recordedEventCount);
			public int FlushCount => Volatile.Read(ref _flushCount);
			public List<ToolboxDataRouterEvent> RecordedEvents { get; } = new List<ToolboxDataRouterEvent>();

			public void RecordEvent(DataRouterEvent eventData)
			{
				Interlocked.Increment(ref _recordedEventCount);
				RecordedEvents.Add((ToolboxDataRouterEvent)eventData);
			}

			public Task FlushEventsAsync()
			{
				if (Interlocked.Increment(ref _flushCount) == 2)
				{
					SecondFlushStarted.TrySetResult();
				}
				FlushStarted.TrySetResult();
				return _flushCompleted.Task;
			}

			public void CompleteFlush()
			{
				_flushCompleted.TrySetResult();
			}

			public void FailFlush(Exception exception)
			{
				TaskCompletionSource failedFlush = _flushCompleted;
				_flushCompleted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
				failedFlush.TrySetException(exception);
			}

			public void CancelFlush()
			{
				TaskCompletionSource canceledFlush = _flushCompleted;
				_flushCompleted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
				canceledFlush.TrySetCanceled();
			}

			public void Dispose()
			{
				Disposed = true;
				DisposedSignal.TrySetResult();
			}
		}
	}
}
