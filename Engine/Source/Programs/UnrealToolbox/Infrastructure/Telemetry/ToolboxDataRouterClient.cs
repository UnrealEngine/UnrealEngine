// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Runtime.ExceptionServices;
using EpicGames.Core;
using EpicGames.Core.Telemetry;
using Microsoft.Extensions.Http;

namespace UnrealToolbox
{
	interface IToolboxDataRouterTelemetryService : IDisposable
	{
		void RecordEvent(DataRouterEvent eventData);
		Task FlushEventsAsync();
	}

	sealed class ToolboxDataRouterClient : IToolboxTelemetrySender
	{
		readonly object _lockObject = new object();
		readonly IToolboxDataRouterTelemetryService _telemetryService;
		readonly HttpClient? _httpClient;
		readonly Dictionary<Task, IReadOnlyList<ToolboxTelemetryEvent>?> _flushTasks = new Dictionary<Task, IReadOnlyList<ToolboxTelemetryEvent>?>();

		bool _disposed;
		Action<IReadOnlyList<ToolboxTelemetryEvent>, Exception>? _deferredFlushFailed;

		internal event Action<IReadOnlyList<ToolboxTelemetryEvent>, Exception>? DeferredFlushFailed
		{
			add
			{
				lock (_lockObject)
				{
					_deferredFlushFailed += value;
				}
			}
			remove
			{
				lock (_lockObject)
				{
					_deferredFlushFailed -= value;
				}
			}
		}

#pragma warning disable CA2000 // The delegated constructor transfers the handler chain to HttpClient ownership.
		public ToolboxDataRouterClient(Uri endpoint)
			: this(CreateDefaultHandler(), endpoint)
		{
		}
#pragma warning restore CA2000

		internal ToolboxDataRouterClient(HttpMessageHandler httpMessageHandler, Uri endpoint)
		{
			ToolboxDataRouterTransportHandler transportHandler = new ToolboxDataRouterTransportHandler(httpMessageHandler);
			HttpClient httpClient = new HttpClient(transportHandler, disposeHandler: true);
			try
			{
				_telemetryService = new ToolboxDataRouterTelemetryService(httpClient, endpoint, transportHandler);
				_httpClient = httpClient;
			}
			catch
			{
				httpClient.Dispose();
				throw;
			}
		}

		internal ToolboxDataRouterClient(IToolboxDataRouterTelemetryService telemetryService)
			: this(null, telemetryService)
		{
		}

		ToolboxDataRouterClient(HttpClient? httpClient, IToolboxDataRouterTelemetryService telemetryService)
		{
			_httpClient = httpClient;
			_telemetryService = telemetryService;
		}

		static HttpMessageHandler CreateDefaultHandler()
		{
			return new PolicyHttpMessageHandler(HttpClientDefaults.GetRetryPolicy())
			{
				InnerHandler = HttpMessageHandlers.CreateDefaultHandler(),
			};
		}

		public async Task SendAsync(IReadOnlyList<ToolboxTelemetryEvent> events, CancellationToken cancellationToken)
		{
			Task flushTask;
			lock (_lockObject)
			{
				if (_disposed)
				{
					return;
				}

				cancellationToken.ThrowIfCancellationRequested();

				foreach (ToolboxTelemetryEvent telemetryEvent in events)
				{
					_telemetryService.RecordEvent(new ToolboxDataRouterEvent(telemetryEvent));
				}

				flushTask = _telemetryService.FlushEventsAsync();
				_flushTasks.Add(flushTask, null);
				_ = flushTask.ContinueWith(static (task, state) => ((ToolboxDataRouterClient)state!).OnFlushCompleted(task), this, CancellationToken.None, TaskContinuationOptions.ExecuteSynchronously, TaskScheduler.Default);
			}

			try
			{
				await flushTask.WaitAsync(cancellationToken);
			}
			catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
			{
				// The uncancelable flush owns this batch, so retry only if its eventual delivery fails.
				lock (_lockObject)
				{
					if (_flushTasks.ContainsKey(flushTask))
					{
						_flushTasks[flushTask] = events;
					}
					else if (flushTask.IsFaulted || flushTask.IsCanceled)
					{
						NotifyDeferredFlushFailure(flushTask, events);
					}
				}
			}
			catch (OperationCanceledException ex)
			{
				throw new TimeoutException("The DataRouter telemetry flush timed out.", ex);
			}
		}

		public void Dispose()
		{
			lock (_lockObject)
			{
				if (_disposed)
				{
					return;
				}

				_disposed = true;
				if (_flushTasks.Count > 0)
				{
					// WaitAsync can abandon the wait, so keep the shared client alive until every flush exits.
					return;
				}
			}

			DisposeCore();
		}

		void OnFlushCompleted(Task flushTask)
		{
			bool shouldDispose = false;
			lock (_lockObject)
			{
				if (_flushTasks.Remove(flushTask, out IReadOnlyList<ToolboxTelemetryEvent>? events) && events != null && (flushTask.IsFaulted || flushTask.IsCanceled))
				{
					NotifyDeferredFlushFailure(flushTask, events);
				}
				shouldDispose = _disposed && _flushTasks.Count == 0;
			}

			if (shouldDispose)
			{
				DisposeCore();
			}
		}

		void NotifyDeferredFlushFailure(Task flushTask, IReadOnlyList<ToolboxTelemetryEvent> events)
		{
			Exception? failure = flushTask.IsCanceled
				? new TimeoutException("The DataRouter telemetry flush timed out.")
				: flushTask.Exception?.GetBaseException();
			if (!_disposed && failure != null)
			{
				Delegate[] handlers = _deferredFlushFailed?.GetInvocationList() ?? Array.Empty<Delegate>();
				foreach (Delegate handler in handlers)
				{
					try
					{
						((Action<IReadOnlyList<ToolboxTelemetryEvent>, Exception>)handler)(events, failure);
					}
					catch (Exception ex)
					{
						Trace.TraceError("Unable to process deferred DataRouter telemetry delivery failure: {0}", ex);
					}
				}
			}
		}

		void DisposeCore()
		{
			_telemetryService.Dispose();
			_httpClient?.Dispose();
		}

		sealed class ToolboxDataRouterTelemetryService : IToolboxDataRouterTelemetryService
		{
			readonly DataRouterTelemetryService _telemetryService;
			readonly ToolboxDataRouterTransportHandler _transportHandler;

			public ToolboxDataRouterTelemetryService(HttpClient httpClient, Uri endpoint, ToolboxDataRouterTransportHandler transportHandler)
			{
				_telemetryService = new DataRouterTelemetryService(httpClient, endpoint);
				_transportHandler = transportHandler;
			}

			public void RecordEvent(DataRouterEvent eventData)
			{
				_telemetryService.RecordEvent(eventData);
			}

			public async Task FlushEventsAsync()
			{
				using ToolboxDataRouterTransportHandler.TransportObservation observation = _transportHandler.ObservePosts();
				await _telemetryService.FlushEventsAsync();
				observation.ThrowIfFailed();
			}

			public void Dispose()
			{
				_telemetryService.Dispose();
			}
		}

		sealed class ToolboxDataRouterTransportHandler : DelegatingHandler
		{
			readonly AsyncLocal<TransportObservation?> _currentObservation = new AsyncLocal<TransportObservation?>();

			public ToolboxDataRouterTransportHandler(HttpMessageHandler innerHandler)
				: base(innerHandler)
			{
			}

			public TransportObservation ObservePosts()
			{
				TransportObservation observation = new TransportObservation(this, _currentObservation.Value);
				_currentObservation.Value = observation;
				return observation;
			}

			protected override async Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
			{
				TransportObservation? observation = request.Method == HttpMethod.Post ? _currentObservation.Value : null;
				try
				{
					HttpResponseMessage response = await base.SendAsync(request, cancellationToken);
					if (observation != null && !response.IsSuccessStatusCode)
					{
						observation.RecordFailure(new HttpRequestException("DataRouter telemetry endpoint returned an unsuccessful status code.", null, response.StatusCode));
					}
					return response;
				}
				catch (OperationCanceledException ex) when (observation != null)
				{
					TimeoutException failure = new TimeoutException("The DataRouter telemetry request timed out.", ex);
					observation.RecordFailure(failure);
					throw failure;
				}
				catch (Exception ex) when (observation != null)
				{
					observation.RecordFailure(ex);
					throw;
				}
			}

			public sealed class TransportObservation : IDisposable
			{
				readonly ToolboxDataRouterTransportHandler _handler;
				readonly TransportObservation? _previous;
				Exception? _failure;

				public TransportObservation(ToolboxDataRouterTransportHandler handler, TransportObservation? previous)
				{
					_handler = handler;
					_previous = previous;
				}

				public void RecordFailure(Exception exception)
				{
					Interlocked.CompareExchange(ref _failure, exception, null);
				}

				public void ThrowIfFailed()
				{
					Exception? failure = Volatile.Read(ref _failure);
					if (failure != null)
					{
						ExceptionDispatchInfo.Capture(failure).Throw();
					}
				}

				public void Dispose()
				{
					_handler._currentObservation.Value = _previous;
				}
			}
		}
	}
}
