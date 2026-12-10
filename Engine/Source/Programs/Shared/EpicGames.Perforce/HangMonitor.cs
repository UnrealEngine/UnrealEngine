// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Diagnostics;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace EpicGames.Perforce
{
	/// <summary>
	/// Runs a background task that reports if the Tick method isn't called within a certain time period
	/// </summary>
	public sealed class HangMonitor : IDisposable
	{
		class Scope : IDisposable
		{
			readonly HangMonitor _hangMonitor;

			public string Activity { get; }
			public TimeSpan ReportInterval { get; }
			public bool QuietOperation { get; }
			public long LastReportTicks { get; set; }

			public Scope(HangMonitor hangMonitor, string activity, TimeSpan reportInterval, bool quietOperation)
			{
				_hangMonitor = hangMonitor;
				Activity = activity;
				ReportInterval = reportInterval;
				QuietOperation = quietOperation;
				LastReportTicks = Stopwatch.GetTimestamp();
			}

			public void Dispose()
			{
				Interlocked.CompareExchange(ref _hangMonitor._scope, null, this);
			}
		}

		readonly SemaphoreSlim _wakeEvent = new(0, 1);
		readonly TimeSpan _interval;
		readonly string _context;
		readonly ILogger _logger;
		long _lastUpdateTicks;
		Scope? _scope;
		BackgroundTask? _hangTask;
		bool _disposed;

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="interval">Default interval after which to log a message</param>
		/// <param name="context">Context for hang messages</param>
		/// <param name="logger">Logger to write to </param>
		public HangMonitor(TimeSpan interval, string context, ILogger logger)
		{
			if (interval <= TimeSpan.Zero)
			{
				throw new ArgumentOutOfRangeException(nameof(interval), "The interval must be greater than zero.");
			}
			_interval = interval;
			_context = context;
			_logger = logger;
		}

		/// <inheritdoc/>
		public void Dispose()
		{
			if (_disposed)
			{
				return;
			}
			_disposed = true;

			if (_hangTask != null)
			{
				Task.Run(async () => await _hangTask.DisposeAsync()).Wait();
				_hangTask = null;
			}
			_wakeEvent.Dispose();
		}

		/// <summary>
		/// Start monitoring for hangs.
		/// </summary>
		/// <param name="activity">Activity to log if a hang is detected</param>
		public IDisposable Start(string activity)
		{
			ObjectDisposedException.ThrowIf(_disposed, this);
			return Start(activity, _interval, false);
		}

		/// <summary>
		/// Start monitoring a quiet operation which is not expected to call <see cref="Tick"/> regularly.
		/// </summary>
		/// <param name="activity">Activity to log</param>
		/// <param name="reportInterval">Minimum interval without a call to <see cref="Tick"/> after which to report that the operation is still running</param>
		public IDisposable StartQuietOperation(string activity, TimeSpan reportInterval)
		{
			ObjectDisposedException.ThrowIf(_disposed, this);
			if (reportInterval <= TimeSpan.Zero)
			{
				throw new ArgumentOutOfRangeException(nameof(reportInterval), "The report interval must be greater than zero.");
			}
			return Start(activity, reportInterval, true);
		}

		IDisposable Start(string activity, TimeSpan reportInterval, bool quietOperation)
		{
			Scope scope = new(this, activity, reportInterval, quietOperation);
			if (Interlocked.CompareExchange(ref _scope, scope, null) != null)
			{
				throw new InvalidOperationException();
			}

			_lastUpdateTicks = Stopwatch.GetTimestamp();
			if (quietOperation)
			{
				_logger.LogInformation("Perforce command started ({Context}): {Activity}", _context, activity);
			}
			if (_wakeEvent.CurrentCount == 0)
			{
				_wakeEvent.Release();
			}
			_hangTask ??= BackgroundTask.StartNew(CheckStatusAsync);

			return scope;
		}

		/// <summary>
		/// Marks the operation as ongoing
		/// </summary>
		public void Tick()
		{
			Interlocked.Exchange(ref _lastUpdateTicks, Stopwatch.GetTimestamp());
		}

		async Task CheckStatusAsync(CancellationToken cancellationToken)
		{
			TimeSpan nextInterval = TimeSpan.Zero;
			for (; ; )
			{
				await _wakeEvent.WaitAsync(nextInterval, cancellationToken);

				Scope? scope = Volatile.Read(ref _scope);
				if (scope == null)
				{
					await _wakeEvent.WaitAsync(cancellationToken);
					nextInterval = TimeSpan.Zero;
					continue;
				}
				nextInterval = _interval < scope.ReportInterval ? _interval : scope.ReportInterval;

				long currentTicks = Stopwatch.GetTimestamp();
				long lastUpdateTicks = Interlocked.Read(ref _lastUpdateTicks);
				if (currentTicks > lastUpdateTicks)
				{
					TimeSpan timeSinceLastUpdate = Stopwatch.GetElapsedTime(lastUpdateTicks, currentTicks);
					TimeSpan timeSinceLastReport = Stopwatch.GetElapsedTime(scope.LastReportTicks, currentTicks);
					TimeSpan timeSinceUpdateOrReport = timeSinceLastUpdate < timeSinceLastReport ? timeSinceLastUpdate : timeSinceLastReport;
					if (timeSinceUpdateOrReport >= scope.ReportInterval)
					{
						scope.LastReportTicks = currentTicks;
						if (scope.QuietOperation)
						{
							_logger.LogInformation("Perforce command still running ({Context}): {Activity}; no output received for {Time}s", _context, scope.Activity, (int)timeSinceLastUpdate.TotalSeconds);
						}
						else
						{
							_logger.LogWarning("Hang detected ({Context}): {Activity} ({Time}s)", _context, scope.Activity, (int)timeSinceLastUpdate.TotalSeconds);
						}
					}
					else
					{
						TimeSpan timeUntilReport = scope.ReportInterval - timeSinceUpdateOrReport;
						nextInterval = nextInterval < timeUntilReport ? nextInterval : timeUntilReport;
					}
				}
			}
		}
	}
}
