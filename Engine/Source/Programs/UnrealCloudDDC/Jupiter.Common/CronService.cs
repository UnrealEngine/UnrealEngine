// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
using System.Diagnostics.Metrics;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;

namespace Jupiter
{
	/// <summary>
	/// A hosted service that runs on a cron schedule instead of a fixed interval, for work that should be pinned to a
	/// particular part of the day.
	/// </summary>
	public abstract class CronService : IHostedService, IAsyncDisposable
	{
		/// <summary>
		/// Longest the loop sleeps in one go. A daily schedule could be waited out with a single 24 hour delay, but then a
		/// configuration reload of the expression - or of a kill switch the subclass reads - would not take effect until
		/// the following day. Waking every minute to re-read is far cheaper than that.
		/// </summary>
		private static readonly TimeSpan s_maxSleep = TimeSpan.FromSeconds(60);

		/// <summary>
		/// Shortest the loop sleeps. The point is only that it is never zero or negative: a due time that has already
		/// passed must not turn the loop into a spin, whatever the schedule is set to.
		/// </summary>
		private static readonly TimeSpan s_minSleep = TimeSpan.FromSeconds(1);

		/// <summary>
		/// Same name BaseStartup subscribes for metrics. Several Meter instances may share a name, so this does not have
		/// to be the one in the container - which matters because this is a base class, and its subclasses have no reason
		/// to take a Meter just so the base can report their liveness.
		/// </summary>
		private static readonly Meter s_meter = new Meter("UnrealCloudDDC");

		/// <summary>
		/// Every started cron service, keyed by name, so the gauge below can report one measurement per service instead of
		/// each service creating an instrument of its own.
		/// </summary>
		private static readonly ConcurrentDictionary<string, CronService> s_running = new ConcurrentDictionary<string, CronService>(StringComparer.Ordinal);

		/// <summary>
		/// How long ago each cron service last completed a pass. This is the signal that a scheduled job has silently
		/// stopped firing, which is otherwise invisible - there is no request to fail and no error to log.
		/// </summary>
		[System.Diagnostics.CodeAnalysis.SuppressMessage("Performance", "CA1823:Avoid unused private fields", Justification = "Creating the observable gauge is the point; it is driven by its callback, never read")]
		private static readonly ObservableGauge<double> s_secondsSinceLastSuccess = s_meter.CreateObservableGauge(
			"cron.seconds_since_last_success",
			ObserveSecondsSinceLastSuccess,
			unit: "s",
			description: "Seconds since a cron service last completed a pass, counted from process start until the first one. Climbing past the interval of the schedule means the service has stopped firing.");

		private readonly string _serviceName;
		private readonly IOptionsMonitor<JupiterSettings> _jupiterSettings;
		private readonly ILogger _logger;
		private readonly CancellationTokenSource _stopping = new CancellationTokenSource();

		/// <summary>
		/// The schedule watermark, in ticks: a pass fires once an occurrence has appeared between this stamp and now.
		/// Testing "does now match the expression" instead would miss almost every firing of "0 1 * * *", because the loop
		/// only looks once a minute and rarely on the exact second the occurrence names.
		///
		/// Advanced on every attempt, successful or not, so a failing pass retries at its next occurrence rather than
		/// every minute; and advanced to the time the pass finished rather than to the occurrence it ran for, so a pass
		/// that overruns its own schedule runs late instead of immediately running once more for each missed occurrence.
		///
		/// Held as ticks and read through Interlocked because the metric callback below observes it from a different
		/// thread than the loop that writes it.
		/// </summary>
		private long _lastAttemptUtcTicks;
		private long _lastSuccessUtcTicks;

		/// <summary>
		/// Offset added to every occurrence, drawn once while starting. A wall clock schedule would otherwise put every
		/// pod in the fleet on the exact same instant, where the fixed interval services it replaces were spread out by
		/// pod start time for free.
		/// </summary>
		private TimeSpan _jitter;

		private CronSchedule? _schedule;
		private string? _scheduleText;
		private TimeZoneInfo? _timeZone;
		private string? _timeZoneId;
		private Task? _loop;
		private int _stopped;
		private bool _disposed;

		protected CronService(string serviceName, IOptionsMonitor<JupiterSettings> jupiterSettings, ILogger logger)
		{
			_serviceName = serviceName;
			_jupiterSettings = jupiterSettings;
			_logger = logger;
		}

		/// <summary>
		/// The zone this service reads its expression in. Taken from the process wide
		/// <see cref="JupiterSettings.ScheduleTimeZone"/> rather than from anything per service, so every cron schedule
		/// in the process reads the same clock and a region only has to set one string.
		/// </summary>
		private TimeZoneInfo ResolveTimeZone()
		{
			string timeZoneId = _jupiterSettings.CurrentValue.ScheduleTimeZone;
			if (string.Equals(timeZoneId, _timeZoneId, StringComparison.Ordinal))
			{
				return _timeZone!;
			}

			if (TryFindTimeZone(timeZoneId, out TimeZoneInfo? resolved, out string? error))
			{
				_logger.LogInformation("Cron service {Service} picked up a new schedule time zone \"{TimeZone}\", replacing \"{PreviousTimeZone}\".", _serviceName, resolved!.Id, _timeZone!.Id);
				_timeZone = resolved;
			}
			else
			{
				// Refused rather than fatal, matching the expression: failing a boot on a bad zone is useful, stopping a
				// running service because someone typed one into a live configuration is not.
				_logger.LogError("Cron service {Service} is ignoring an unresolvable schedule time zone ({Error}) and staying on \"{PreviousTimeZone}\".", _serviceName, error, _timeZone!.Id);
			}

			_timeZoneId = timeZoneId;
			return _timeZone!;
		}

		public bool Running => _loop != null;

		/// <summary>
		/// When this service last completed a pass, or when it started if it has not completed one yet.
		/// </summary>
		public DateTime LastSuccessUtc => new DateTime(Interlocked.Read(ref _lastSuccessUtcTicks), DateTimeKind.Utc);

		/// <summary>
		/// The cron expression to run on, read in the zone named by
		/// <see cref="JupiterSettings.ScheduleTimeZone"/>. Read again on every tick rather than captured, so
		/// changing it in configuration takes effect within a minute instead of at the next process restart.
		/// </summary>
		protected abstract string CronExpression { get; }

		/// <summary>
		/// Width of the window the per-pod jitter is drawn from. Keep it well below the interval of
		/// <see cref="CronExpression"/>; jitter wider than that interval pushes each pass past the following occurrence
		/// and stretches the effective period.
		/// </summary>
		protected virtual TimeSpan JitterWindow => TimeSpan.Zero;

		/// <summary>
		/// Whether this service should run at all. Checked once, while starting; a service that returns false never
		/// validates its expression, so a deployment that does not use this service cannot be failed by its schedule.
		/// </summary>
		protected virtual bool ShouldStart()
		{
			return true;
		}

		/// <summary>
		/// One scheduled pass. Must honour <paramref name="cancellationToken"/>: <see cref="StopAsync"/> waits for this to
		/// return, so anything that ignores cancellation extends pod drain by however long a pass takes.
		/// </summary>
		public abstract Task OnRunAsync(CancellationToken cancellationToken);

		protected virtual Task OnStartingAsync()
		{
			return Task.CompletedTask;
		}

		protected virtual Task OnStoppingAsync()
		{
			return Task.CompletedTask;
		}

		public async Task StartAsync(CancellationToken cancellationToken)
		{
			bool shouldStart = ShouldStart();
			_logger.LogInformation("Cron service {Service} initialized, will run: {WillRun}.", _serviceName, shouldStart);

			await OnStartingAsync();

			if (!shouldStart)
			{
				return;
			}

			// Both read once into a local. Reading the live property twice would let a configuration change land between
			// the two, leaving the remembered text describing something the parsed schedule is not - which then looks
			// unchanged to ResolveSchedule, so the service would keep running the old one.
			//
			// Parsed here rather than on the first tick: an expression that only threw when it fired would leave the
			// service silently never running, and the only symptom would be the work not getting done. The zone is
			// resolved here for the same reason - one this container cannot resolve has to fail the boot, not leave
			// every schedule silently running in UTC.
			string cronExpression = CronExpression;
			_schedule = CronSchedule.Parse(cronExpression);
			_scheduleText = cronExpression;

			string timeZoneId = _jupiterSettings.CurrentValue.ScheduleTimeZone;
			_timeZone = FindTimeZone(timeZoneId);
			_timeZoneId = timeZoneId;

			TimeSpan jitterWindow = JitterWindow;
			_jitter = jitterWindow > TimeSpan.Zero ? TimeSpan.FromTicks(Random.Shared.NextInt64(jitterWindow.Ticks)) : TimeSpan.Zero;

			long nowTicks = DateTime.UtcNow.Ticks;
			Interlocked.Exchange(ref _lastAttemptUtcTicks, nowTicks);
			Interlocked.Exchange(ref _lastSuccessUtcTicks, nowTicks);

			_logger.LogInformation("Cron service {Service} scheduled on \"{CronExpression}\" in {TimeZone} with {JitterSeconds} s of jitter, next pass at {NextPassUtc} UTC.", _serviceName, _schedule.Expression, _timeZone.Id, _jitter.TotalSeconds, ResolveDueTime());

			s_running[_serviceName] = this;
			_loop = Task.Run(() => RunLoopAsync(_stopping.Token), CancellationToken.None);
		}

		public async Task StopAsync(CancellationToken cancellationToken)
		{
			// The host stops this service and then the container disposes the same instance, because it is registered as
			// both a singleton and a hosted service - so without this, OnStoppingAsync runs twice for any subclass that
			// overrides it.
			if (Interlocked.Exchange(ref _stopped, 1) != 0)
			{
				return;
			}

			_logger.LogInformation("Cron service {Service} stopping.", _serviceName);

			s_running.TryRemove(_serviceName, out CronService? _);

			// cancelled before waiting, not after. The equivalent in PollingService disposes its timer first, which waits
			// for the in-flight callback, and so makes every cancellation check inside the poll dead code during a drain.
			await _stopping.CancelAsync();

			Task? loop = _loop;
			_loop = null;
			if (loop != null)
			{
				try
				{
					// Waits for the pass to drain, but not past the host's shutdown budget: cancellationToken fires when
					// the host has given up waiting, and abandoning the wait there is the whole reason it is passed in. A
					// pass that honours its own token never reaches that; one that does not would otherwise hold the pod
					// until it is killed.
					await loop.WaitAsync(cancellationToken);
				}
				catch (OperationCanceledException)
				{
					// either the loop stopping normally, or the host giving up on it - the latter is worth saying so a
					// pass that ignores cancellation is visible rather than just slow
					if (cancellationToken.IsCancellationRequested && !loop.IsCompleted)
					{
						_logger.LogWarning("Cron service {Service} was still running a pass when the host's shutdown budget expired, abandoning the wait.", _serviceName);
					}
				}
			}

			await OnStoppingAsync();
		}

		public async ValueTask DisposeAsync()
		{
			if (_disposed)
			{
				return;
			}

			_disposed = true;

			await StopAsync(CancellationToken.None);

			_stopping.Dispose();

			GC.SuppressFinalize(this);
		}

		/// <summary>
		/// The instant the next pass is due, or null when the expression has no next occurrence. Pure, so the scheduling
		/// decision can be tested without a clock.
		///
		/// The expression is read in <paramref name="timeZone"/>, so the watermark is converted into that zone, matched
		/// against the wall clock there, and the result converted back. That is what lets one expression mean the same
		/// hour of the working day in every region, with only the zone differing between them.
		/// </summary>
		public static DateTime? GetDueTime(CronSchedule schedule, DateTime lastAttemptUtc, TimeSpan jitter, TimeZoneInfo timeZone)
		{
			// Kind is dropped going in, because a converted instant is a wall clock reading rather than a UTC one, and
			// ConvertTimeToUtc below refuses a value still marked UTC. It also keeps the UTC zone on the same path as
			// every other one rather than special casing it.
			DateTime localAfter = DateTime.SpecifyKind(TimeZoneInfo.ConvertTimeFromUtc(lastAttemptUtc, timeZone), DateTimeKind.Unspecified);

			DateTime? occurrence = schedule.GetNextOccurrence(localAfter);
			if (!occurrence.HasValue)
			{
				return null;
			}

			DateTime local = occurrence.Value;

			// Spring forward: this wall clock reading does not exist in this zone, so it is walked to the first minute
			// that does. The pass then fires as the clock jumps the gap rather than being dropped for the day - losing a
			// run once a year is not acceptable for work whose whole purpose is to bound how stale things get. The loop
			// is bounded by the length of a DST gap, which is an hour in most zones and never more than two.
			while (timeZone.IsInvalidTime(local))
			{
				local = local.AddMinutes(1);
			}

			// Fall back: an ambiguous reading happens twice, and ConvertTimeToUtc resolves it to standard time. So the
			// pass fires once, on the second pass of the clock, rather than twice.
			return TimeZoneInfo.ConvertTimeToUtc(local, timeZone) + jitter;
		}

		/// <summary>
		/// Resolves a configured zone id, or <see cref="TimeZoneInfo.Utc"/> when none is set. Reports why it failed
		/// rather than throwing, for the caller that is reloading configuration and can only log it.
		/// </summary>
		public static bool TryFindTimeZone(string? timeZoneId, out TimeZoneInfo? timeZone, out string? error)
		{
			timeZone = null;
			error = null;

			if (string.IsNullOrWhiteSpace(timeZoneId))
			{
				timeZone = TimeZoneInfo.Utc;
				return true;
			}

			try
			{
				timeZone = TimeZoneInfo.FindSystemTimeZoneById(timeZoneId.Trim());
				return true;
			}
			catch (Exception e) when (e is TimeZoneNotFoundException or InvalidTimeZoneException)
			{
				// Worth spelling out: the same failure covers both a typo and an image with no time zone database, and
				// those need different fixes. Falling back to UTC instead would be silent and is the whole thing to avoid.
				error = $"\"{timeZoneId}\" could not be resolved ({e.GetType().Name}). Use an IANA id such as \"Europe/Berlin\", or leave it empty to schedule in UTC. If the id is right, this container is missing its time zone database";
				return false;
			}
		}

		/// <summary>
		/// Resolves a configured zone id, throwing if it cannot be. Used while starting, so a deployment that names a
		/// zone this container cannot resolve fails its boot instead of quietly running every schedule in UTC.
		/// </summary>
		/// <exception cref="TimeZoneNotFoundException">The id is unknown, or there is no time zone database.</exception>
		public static TimeZoneInfo FindTimeZone(string? timeZoneId)
		{
			if (!TryFindTimeZone(timeZoneId, out TimeZoneInfo? timeZone, out string? error))
			{
				throw new TimeZoneNotFoundException($"Invalid schedule time zone: {error}");
			}

			return timeZone!;
		}

		/// <summary>
		/// How long to sleep before looking again. Clamped to between one second and a minute: the upper bound is what
		/// lets a configuration change land within a minute, and the lower bound is what stops an already passed due time
		/// from spinning the loop.
		/// </summary>
		public static TimeSpan GetSleepDuration(DateTime utcNow, DateTime? dueUtc)
		{
			TimeSpan sleep = s_maxSleep;

			if (dueUtc.HasValue)
			{
				TimeSpan untilDue = dueUtc.Value - utcNow;
				if (untilDue < sleep)
				{
					sleep = untilDue;
				}
			}

			if (sleep < s_minSleep)
			{
				sleep = s_minSleep;
			}

			return sleep;
		}

		private async Task RunLoopAsync(CancellationToken cancellationToken)
		{
			// sleeping first and testing afterwards, so that every path through the loop waits at least the floor in
			// GetSleepDuration - no schedule can turn this into a spin
			while (!cancellationToken.IsCancellationRequested)
			{
				try
				{
					await Task.Delay(GetSleepDuration(DateTime.UtcNow, ResolveDueTime()), cancellationToken);

					if (cancellationToken.IsCancellationRequested)
					{
						break;
					}

					// recomputed after the sleep rather than reused, because the expression may have changed during it
					DateTime? dueUtc = ResolveDueTime();
					if (dueUtc.HasValue && dueUtc.Value <= DateTime.UtcNow)
					{
						await RunOnceAsync(cancellationToken);
					}
				}
				catch (OperationCanceledException)
				{
					break;
				}
				catch (Exception e)
				{
					// Resolving what is due re-reads the expression from the subclass and the zone from IOptionsMonitor
					// on every tick, so a configuration reload that fails validation throws here rather than in the pass.
					// Letting that fault the loop would leave the service permanently dead while Running still reported
					// true, and nothing would say so until shutdown - the silent no-op this class exists to avoid. So it
					// is logged and retried, with a full sleep first so a persistent failure does not spin.
					_logger.LogError(e, "Cron service {Service} failed to work out when it is next due, retrying shortly.", _serviceName);

					try
					{
						await Task.Delay(s_maxSleep, cancellationToken);
					}
					catch (OperationCanceledException)
					{
						break;
					}
				}
			}
		}

		private DateTime? ResolveDueTime()
		{
			return GetDueTime(ResolveSchedule(), new DateTime(Interlocked.Read(ref _lastAttemptUtcTicks), DateTimeKind.Utc), _jitter, ResolveTimeZone());
		}

		private async Task RunOnceAsync(CancellationToken cancellationToken)
		{
			long startTimestamp = Stopwatch.GetTimestamp();

			try
			{
				await OnRunAsync(cancellationToken);

				Interlocked.Exchange(ref _lastSuccessUtcTicks, DateTime.UtcNow.Ticks);
				_logger.LogInformation("Cron service {Service} completed a pass in {ElapsedMs} ms.", _serviceName, Stopwatch.GetElapsedTime(startTimestamp).TotalMilliseconds);
			}
			catch (OperationCanceledException)
			{
				_logger.LogWarning("Cron service {Service} pass cancelled after {ElapsedMs} ms.", _serviceName, Stopwatch.GetElapsedTime(startTimestamp).TotalMilliseconds);
			}
			catch (Exception e)
			{
				_logger.LogError(e, "Cron service {Service} pass failed after {ElapsedMs} ms, it will run again at its next occurrence.", _serviceName, Stopwatch.GetElapsedTime(startTimestamp).TotalMilliseconds);
			}
			finally
			{
				// advanced whatever happened, so a pass that keeps throwing retries on schedule instead of every minute
				Interlocked.Exchange(ref _lastAttemptUtcTicks, DateTime.UtcNow.Ticks);
			}
		}

		/// <summary>
		/// The schedule to use for this tick, re-parsed only when <see cref="CronExpression"/> has actually changed. An
		/// expression that becomes invalid through a configuration reload is refused and the previous one kept: failing a
		/// boot on a bad expression is useful, silently stopping a running service on one is not.
		/// </summary>
		private CronSchedule ResolveSchedule()
		{
			string expression = CronExpression;
			if (string.Equals(expression, _scheduleText, StringComparison.Ordinal))
			{
				return _schedule!;
			}

			if (CronSchedule.TryParse(expression, out CronSchedule? parsed, out string? error))
			{
				_logger.LogInformation("Cron service {Service} picked up a new schedule \"{CronExpression}\", replacing \"{PreviousCronExpression}\".", _serviceName, expression, _schedule!.Expression);
				_schedule = parsed;
			}
			else
			{
				_logger.LogError("Cron service {Service} is ignoring the invalid cron expression \"{CronExpression}\" ({Error}) and staying on \"{PreviousCronExpression}\".", _serviceName, expression, error, _schedule!.Expression);
			}

			// recorded even when the expression was refused, so the failure is logged once per change rather than once a minute
			_scheduleText = expression;
			return _schedule!;
		}

		private static IEnumerable<Measurement<double>> ObserveSecondsSinceLastSuccess()
		{
			DateTime nowUtc = DateTime.UtcNow;
			foreach (KeyValuePair<string, CronService> service in s_running)
			{
				yield return new Measurement<double>((nowUtc - service.Value.LastSuccessUtc).TotalSeconds, new KeyValuePair<string, object?>("cron.service", service.Key));
			}
		}
	}
}
