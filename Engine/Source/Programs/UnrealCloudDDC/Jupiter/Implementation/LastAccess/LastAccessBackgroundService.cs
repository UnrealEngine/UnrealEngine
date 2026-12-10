// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.ComponentModel.DataAnnotations;
using System.Diagnostics.Metrics;
using System.Threading;
using System.Threading.Tasks;
using Cassandra;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;
using OpenTelemetry.Trace;

namespace Jupiter.Implementation
{
	/// <summary>Processes one last-access snapshot at a time, without overlapping rollups or a shutdown flush.</summary>
	public sealed class LastAccessBackgroundService : BackgroundService, ILastAccessServiceStatus
	{
		private readonly ILastAccessCache<LastAccessRecord> _cache;
		private readonly IReferencesStore _store;
		private readonly LastAccessPolicy _policy;
		private readonly TimeProvider _clock;
		private readonly TimeSpan _rollupInterval;
		private readonly LastAccessWriteDelay _delay;
		private readonly Tracer _tracer;
		private readonly ILogger<LastAccessBackgroundService> _logger;
		private readonly Counter<long> _attempts;
		private readonly Counter<long> _writes;
		private readonly Histogram<double> _latency;
		private readonly Histogram<double> _lag;
		private readonly Histogram<double> _processingDuration;
		private int _processingRecords;
		private int _activeOperations;
		private int _running;
		private long? _lastErrorSummary;
		private long _failuresSinceSummary;

		public LastAccessBackgroundService(IOptionsMonitor<UnrealCloudDDCSettings> settings, ILastAccessCache<LastAccessRecord> cache, IReferencesStore store, LastAccessPolicy policy, Meter meter, Tracer tracer, ILogger<LastAccessBackgroundService> logger, TimeProvider? clock = null)
		{
			UnrealCloudDDCSettings configuration = settings.CurrentValue;
			Validator.ValidateObject(configuration, new ValidationContext(configuration), validateAllProperties: true);
			if (configuration.LastAccessMaxWriteDelayMs < configuration.LastAccessWriteDelayMs)
			{
				throw new ArgumentException("The maximum last-access write delay must be at least the base delay.", nameof(settings));
			}
			_cache = cache;
			_store = store;
			_policy = policy;
			_clock = clock ?? TimeProvider.System;
			_rollupInterval = TimeSpan.FromSeconds(configuration.LastAccessRollupFrequencySeconds);
			_delay = new LastAccessWriteDelay(configuration.LastAccessWriteDelayMs, configuration.LastAccessMaxWriteDelayMs);
			_tracer = tracer;
			_logger = logger;
			_attempts = meter.CreateCounter<long>("last_access.attempts");
			_writes = meter.CreateCounter<long>("last_access.writes");
			_latency = meter.CreateHistogram<double>("last_access.backend_duration", "s");
			_lag = meter.CreateHistogram<double>("last_access.write_lag", "s");
			_processingDuration = meter.CreateHistogram<double>("last_access.processing_duration", "s");
			meter.CreateObservableGauge("last_access.processing_records", () => Volatile.Read(ref _processingRecords));
			meter.CreateObservableGauge("last_access.active_operations", () => Volatile.Read(ref _activeOperations));
			meter.CreateObservableGauge("last_access.coordinators", () => Running ? 1 : 0);
			meter.CreateObservableGauge("last_access.write_delay", () => _delay.Milliseconds, "ms");
		}

		public bool Running => Volatile.Read(ref _running) != 0;

		protected override async Task ExecuteAsync(CancellationToken stoppingToken)
		{
			Volatile.Write(ref _running, 1);
			try
			{
				while (!stoppingToken.IsCancellationRequested)
				{
					long started = _clock.GetTimestamp();
					try
					{
						await ProcessSnapshotAsync(stoppingToken);
					}
					catch (OperationCanceledException) when (stoppingToken.IsCancellationRequested)
					{
						throw;
					}
					catch (Exception exception)
					{
						ReportFailure(exception);
					}

					// A slow rollup immediately proceeds to the next snapshot; a fast one waits out its interval.
					TimeSpan remaining = _rollupInterval - _clock.GetElapsedTime(started);
					if (remaining > TimeSpan.Zero)
					{
						await Task.Delay(remaining, _clock, stoppingToken);
					}
				}
			}
			catch (OperationCanceledException) when (stoppingToken.IsCancellationRequested)
			{
				// Best effort: no final snapshot, and no waiting for a backend that ignores cancellation.
			}
			finally
			{
				Volatile.Write(ref _running, 0);
			}
		}

		private async Task ProcessSnapshotAsync(CancellationToken cancellationToken)
		{
			List<(LastAccessRecord, DateTime)> records = await _cache.GetLastAccessedRecords();
			Volatile.Write(ref _processingRecords, records.Count);
			long started = _clock.GetTimestamp();
			try
			{
				for (int index = 0; index < records.Count; index++)
				{
					cancellationToken.ThrowIfCancellationRequested();
					await ProcessRecordAsync(records[index].Item1, records[index].Item2, cancellationToken);
					records[index] = default;
					Interlocked.Decrement(ref _processingRecords);
				}
			}
			finally
			{
				records.Clear();
				Volatile.Write(ref _processingRecords, 0);
				_processingDuration.Record(_clock.GetElapsedTime(started).TotalSeconds);
			}
		}

		private async Task ProcessRecordAsync(LastAccessRecord record, DateTime observed, CancellationToken cancellationToken)
		{
			string outcome = "skipped";
			try
			{
				if (!_policy.ShouldTrack(record.Namespace))
				{
					return;
				}
				cancellationToken.ThrowIfCancellationRequested();
				_attempts.Add(1);
				Task update = UpdateAsync(record, observed, cancellationToken);
				try
				{
					await update.WaitAsync(cancellationToken);
				}
				catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
				{
					_ = ObserveAbandonedAsync(update);
					throw;
				}
				_delay.RecordSuccess();
				outcome = "success";
				_lag.Record(Math.Max(0, (_clock.GetUtcNow().UtcDateTime - observed.ToUniversalTime()).TotalSeconds));
			}
			catch (RefNotFoundException)
			{
				outcome = "missing";
			}
			catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
			{
				outcome = "abandoned";
				throw;
			}
			catch (Exception exception)
			{
				outcome = "failure";
				_delay.RecordFailure(exception);
				ReportFailure(exception);
			}
			finally
			{
				_writes.Add(1, new KeyValuePair<string, object?>("outcome", outcome));
			}

			// Every attempt pays the current delay, including failures and missing references. No idle credit accumulates.
			await Task.Delay(TimeSpan.FromMilliseconds(_delay.Milliseconds), _clock, cancellationToken);
		}

		private async Task UpdateAsync(LastAccessRecord record, DateTime observed, CancellationToken cancellationToken)
		{
			using TelemetrySpan scope = _tracer.StartActiveSpan("lastAccess.update")
				.SetAttribute("operation.name", "lastAccess.update")
				.SetAttribute("resource.name", $"{record.Namespace}:{record.Bucket}.{record.Key}");
			long started = _clock.GetTimestamp();
			Interlocked.Increment(ref _activeOperations);
			try
			{
				await _store.UpdateLastAccessTimeAsync(record.Namespace, record.Bucket, record.Key, observed, cancellationToken);
			}
			finally
			{
				Interlocked.Decrement(ref _activeOperations);
				_latency.Record(_clock.GetElapsedTime(started).TotalSeconds);
			}
		}

		private void ReportFailure(Exception exception)
		{
			_failuresSinceSummary++;
			if (_lastErrorSummary == null || _clock.GetElapsedTime(_lastErrorSummary.Value) >= TimeSpan.FromMinutes(1))
			{
				_logger.LogWarning(exception, "Last-access processing failed {FailureCount} times since the previous summary; failed observations are dropped", _failuresSinceSummary);
				_failuresSinceSummary = 0;
				_lastErrorSummary = _clock.GetTimestamp();
			}
		}

		private static async Task ObserveAbandonedAsync(Task update)
		{
			try
			{
				await update;
			}
			catch (Exception)
			{
				// WaitAsync cannot cancel Scylla mapper calls. Observe the abandoned operation's eventual fault.
			}
		}
	}

	internal sealed class LastAccessWriteDelay
	{
		private readonly int _minimum;
		private readonly int _maximum;
		private int _milliseconds;

		public LastAccessWriteDelay(int minimum, int maximum)
		{
			_minimum = minimum;
			_maximum = maximum;
			_milliseconds = minimum;
		}

		public int Milliseconds => Volatile.Read(ref _milliseconds);

		public void RecordSuccess() => Volatile.Write(ref _milliseconds, Math.Max(_minimum, _milliseconds - 1));

		public void RecordFailure(Exception exception)
		{
			if (IsDatabaseFailure(exception))
			{
				Volatile.Write(ref _milliseconds, Math.Min(_maximum, _milliseconds * 2));
			}
		}

		private static bool IsDatabaseFailure(Exception exception)
		{
			if (exception is DriverException or TimeoutException)
			{
				return true;
			}
			if (exception is AggregateException aggregate)
			{
				foreach (Exception inner in aggregate.InnerExceptions)
				{
					if (IsDatabaseFailure(inner))
					{
						return true;
					}
				}
			}
			return exception.InnerException is Exception cause && IsDatabaseFailure(cause);
		}
	}
}
