// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	sealed class DataRouterToolboxTelemetry : IToolboxTelemetry
	{
		readonly IToolboxTelemetrySender _telemetrySender;
		readonly ToolboxTelemetryBuffer _buffer;
		readonly ILogger _logger;
		readonly SemaphoreSlim _sendSignal = new SemaphoreSlim(0);
		readonly SemaphoreSlim _sendLock = new SemaphoreSlim(1, 1);
		readonly CancellationTokenSource _stopSource = new CancellationTokenSource();
		readonly Task? _backgroundSenderTask;

		long _lastLoggedDroppedEventCount;
		long _deliveryFailureCount;
		long _reportedDroppedEventCount;
		long _reportedDeliveryFailureCount;
		int _sendPending;

		public string SessionId { get; }

		public DataRouterToolboxTelemetry(string sessionId, IToolboxTelemetrySender telemetrySender, int maxQueueLength, ILogger<DataRouterToolboxTelemetry> logger)
			: this(sessionId, telemetrySender, maxQueueLength, logger, startBackgroundSender: true)
		{
		}

		internal DataRouterToolboxTelemetry(string sessionId, IToolboxTelemetrySender telemetrySender, int maxQueueLength, ILogger<DataRouterToolboxTelemetry> logger, bool startBackgroundSender)
		{
			SessionId = sessionId;
			_telemetrySender = telemetrySender;
			_buffer = new ToolboxTelemetryBuffer(maxQueueLength);
			_logger = logger;
			if (telemetrySender is ToolboxDataRouterClient dataRouterClient)
			{
				dataRouterClient.DeferredFlushFailed += OnDeferredFlushFailed;
			}

			if (startBackgroundSender)
			{
				_backgroundSenderTask = Task.Run(SendLoopAsync);
			}
		}

		internal long DroppedEventCount => _buffer.DroppedEventCount;

		public void Record(ToolboxTelemetryEvent telemetryEvent)
		{
			try
			{
				ToolboxTelemetryEvent redactedEvent = ToolboxTelemetryRedactor.RedactEvent(telemetryEvent);
				_buffer.Enqueue(redactedEvent);
				LogDroppedEventCount();
				SignalBackgroundSender();
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Failed to queue telemetry event: {Message}", ex.Message);
			}
		}

		public async Task FlushAsync(TimeSpan timeout, CancellationToken cancellationToken)
		{
			try
			{
				using CancellationTokenSource timeoutSource = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
				timeoutSource.CancelAfter(timeout);
				await SendBufferedEventsAsync(timeoutSource.Token);
			}
			catch (OperationCanceledException)
			{
				if (_logger.IsEnabled(LogLevel.Debug))
				{
					_logger.LogDebug("Telemetry flush timed out after {TimeoutMs}ms", timeout.TotalMilliseconds);
				}
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Telemetry flush failed: {Message}", ex.Message);
			}
		}

		public async ValueTask DisposeAsync()
		{
			await _stopSource.CancelAsync();
			_sendSignal.Release();

			if (_backgroundSenderTask != null)
			{
				try
				{
					await _backgroundSenderTask;
				}
				catch (OperationCanceledException)
				{
				}
			}

			await FlushAsync(TimeSpan.FromSeconds(2), CancellationToken.None);
			if (_telemetrySender is ToolboxDataRouterClient dataRouterClient)
			{
				dataRouterClient.DeferredFlushFailed -= OnDeferredFlushFailed;
			}
			_stopSource.Dispose();
			_sendSignal.Dispose();
			_sendLock.Dispose();
			_telemetrySender.Dispose();
		}

		async Task SendLoopAsync()
		{
			while (!_stopSource.IsCancellationRequested)
			{
				await _sendSignal.WaitAsync(_stopSource.Token);
				Interlocked.Exchange(ref _sendPending, 0);
				await SendBufferedEventsAsync(_stopSource.Token);
			}
		}

		async Task SendBufferedEventsAsync(CancellationToken cancellationToken)
		{
			await _sendLock.WaitAsync(cancellationToken);
			IReadOnlyList<ToolboxTelemetryEvent>? events = null;
			try
			{
				events = _buffer.Drain();
				if (events.Count == 0)
				{
					return;
				}

				long droppedEventCount = _buffer.DroppedEventCount;
				long deliveryFailureCount = Interlocked.Read(ref _deliveryFailureCount);
				IReadOnlyList<ToolboxTelemetryEvent> eventsToSend = AddDeliveryHealth(events, droppedEventCount, deliveryFailureCount);
				await _telemetrySender.SendAsync(eventsToSend, cancellationToken);
				_reportedDroppedEventCount = droppedEventCount;
				_reportedDeliveryFailureCount = deliveryFailureCount;
			}
			catch (OperationCanceledException)
			{
				if (events != null)
				{
					_buffer.RequeueFront(events);
					LogDroppedEventCount();
				}
				throw;
			}
			catch (Exception ex)
			{
				Interlocked.Increment(ref _deliveryFailureCount);
				if (events != null)
				{
					_buffer.RequeueFront(events);
					LogDroppedEventCount();
				}
				_logger.LogWarning(ex, "Failed to send telemetry events: {Message}", ex.Message);
			}
			finally
			{
				_sendLock.Release();
			}
		}

		void OnDeferredFlushFailed(IReadOnlyList<ToolboxTelemetryEvent> events, Exception exception)
		{
			Interlocked.Increment(ref _deliveryFailureCount);
			_buffer.RequeueFront(events);
			LogDroppedEventCount();
			_logger.LogWarning(exception, "Failed to send telemetry events after the flush wait was cancelled");
			if (!_stopSource.IsCancellationRequested)
			{
				SignalBackgroundSender();
			}
		}

		IReadOnlyList<ToolboxTelemetryEvent> AddDeliveryHealth(IReadOnlyList<ToolboxTelemetryEvent> events, long droppedEventCount, long deliveryFailureCount)
		{
			long unreportedDroppedEventCount = droppedEventCount - _reportedDroppedEventCount;
			long unreportedDeliveryFailureCount = deliveryFailureCount - _reportedDeliveryFailureCount;
			bool hasPreviousDeliveryHealth = events[0].Properties.ContainsKey("droppedEventCount")
				|| events[0].Properties.ContainsKey("deliveryFailureCount");
			if (unreportedDroppedEventCount == 0 && unreportedDeliveryFailureCount == 0 && !hasPreviousDeliveryHealth)
			{
				return events;
			}

			Dictionary<string, object?> properties = new Dictionary<string, object?>(events[0].Properties);
			properties.Remove("droppedEventCount");
			properties.Remove("deliveryFailureCount");
			if (unreportedDroppedEventCount > 0)
			{
				properties["droppedEventCount"] = unreportedDroppedEventCount;
			}
			if (unreportedDeliveryFailureCount > 0)
			{
				properties["deliveryFailureCount"] = unreportedDeliveryFailureCount;
			}

			List<ToolboxTelemetryEvent> enrichedEvents = new List<ToolboxTelemetryEvent>(events);
			enrichedEvents[0] = events[0] with { Properties = ToolboxTelemetryRedactor.RedactProperties(properties) };
			return enrichedEvents;
		}

		void SignalBackgroundSender()
		{
			if (_backgroundSenderTask != null && Interlocked.Exchange(ref _sendPending, 1) == 0)
			{
				_sendSignal.Release();
			}
		}

		void LogDroppedEventCount()
		{
			long droppedEventCount = _buffer.DroppedEventCount;
			if (droppedEventCount != _lastLoggedDroppedEventCount)
			{
				_lastLoggedDroppedEventCount = droppedEventCount;
				_logger.LogWarning("Dropped {DroppedEventCount} telemetry events because the local queue was full", droppedEventCount);
			}
		}
	}
}
