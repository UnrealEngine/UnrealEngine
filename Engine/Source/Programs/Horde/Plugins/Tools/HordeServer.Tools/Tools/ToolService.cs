// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Concurrent;
using EpicGames.Core;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;
using OpenTelemetry.Trace;

namespace HordeServer.Tools
{
	/// <summary>
	/// Background service for tool work which is too slow to run while a client is waiting for a response.
	/// </summary>
	/// <remarks>
	/// Currently this only builds the precomputed tar.zst archives used to serve downloads straight from the
	/// storage backend. Building one takes minutes for a large tool, so it cannot happen on the request which
	/// creates the deployment; instead deployments are published immediately and picked up here on the next pass.
	///
	/// Nothing is queued in memory, which means the same pass also backfills deployments whose archive was lost
	/// to a restart mid-build, and deployments which predate precomputed archives altogether. Any deployment with
	/// no archive recorded is simply a deployment to build one for, whatever the reason.
	/// </remarks>
	public sealed class ToolService : IHostedService, IAsyncDisposable
	{
		/// <summary>
		/// How often to look for deployments without an archive. Downloads fall back to assembling the archive on
		/// demand until one lands, so this only needs to be short relative to a deployment's rollout window.
		/// </summary>
		static TimeSpan ArchiveInterval { get; } = TimeSpan.FromMinutes(1.0);

		/// <summary>
		/// How long a single pass will keep starting new archives for. Only one server builds archives at a
		/// time, so without a budget a large backlog would hold the pass for hours and a deployment created
		/// while it drained would wait behind all of it. Yielding lets the next pass re-order the work with
		/// that new deployment at the front. Nothing is lost by stopping early; the leftovers are simply still
		/// missing an archive next time.
		/// </summary>
		static TimeSpan MaxPassDuration { get; } = TimeSpan.FromMinutes(5.0);

		/// <summary>
		/// Delay before retrying a deployment whose archive could not be built. Doubles with each consecutive
		/// failure, so a deployment which can never produce an archive stops consuming the pass.
		/// </summary>
		static readonly TimeSpan s_minRetryDelay = TimeSpan.FromMinutes(5.0);

		/// <summary>
		/// Longest delay that consecutive failures can back off to
		/// </summary>
		static readonly TimeSpan s_maxRetryDelay = TimeSpan.FromHours(6.0);

		class FailureInfo
		{
			public int Count { get; set; }
			public DateTime RetryTimeUtc { get; set; }
		}

		readonly ToolCollection _toolCollection;
		readonly IClock _clock;
		readonly IOptions<ToolsServerConfig> _toolsServerConfig;
		readonly ToolMetrics _metrics;
		readonly Tracer _tracer;
		readonly ILogger _logger;

		// Deployments whose archive could not be built, and when they are next worth trying again. Deliberately
		// per-process rather than shared: this only exists to stop a deployment which can never produce an
		// archive from burning CPU on every pass, and losing it to a restart just means one more attempt.
		// Concurrent because a pass invoked directly can overlap a ticker-driven one; the entries themselves are
		// advisory, so a lost update just means one more retry than intended.
		readonly ConcurrentDictionary<ToolDeploymentRef, FailureInfo> _failures = new ConcurrentDictionary<ToolDeploymentRef, FailureInfo>();

#pragma warning disable CA2213
		readonly ITicker _ticker;
#pragma warning restore CA2213

		/// <summary>
		/// Constructor
		/// </summary>
		public ToolService(ToolCollection toolCollection, IClock clock, IOptions<ToolsServerConfig> toolsServerConfig, ToolMetrics metrics, Tracer tracer, ILogger<ToolService> logger)
		{
			_toolCollection = toolCollection;
			_clock = clock;
			_toolsServerConfig = toolsServerConfig;
			_metrics = metrics;
			_tracer = tracer;
			_logger = logger;

			// Shared, so that only one server in the cluster is compressing archives at a time. The lock is held
			// and renewed for as long as a pass runs, so a pass which outlives the interval is not doubled up on.
			_ticker = clock.AddSharedTicker<ToolService>(ArchiveInterval, TickAsync, logger);
		}

		/// <inheritdoc/>
		public Task StartAsync(CancellationToken cancellationToken) => _ticker.StartAsync();

		/// <inheritdoc/>
		public Task StopAsync(CancellationToken cancellationToken) => _ticker.StopAsync();

		/// <inheritdoc/>
		public ValueTask DisposeAsync() => _ticker.DisposeAsync();

		/// <summary>
		/// Runs a single pass, building archives for any deployments which do not have one.
		/// </summary>
		/// <remarks>
		/// Passes never overlap in normal operation: a ticker awaits each callback before scheduling the next,
		/// and the shared ticker's lock keeps the other servers out for as long as this one runs. Two passes
		/// racing would still be safe rather than wasteful - archives are deterministic and keyed by deployment
		/// id, so both would write identical bytes and only the first commit would take effect.
		/// </remarks>
		internal async ValueTask TickAsync(CancellationToken cancellationToken)
		{
			ToolsServerConfig serverConfig = _toolsServerConfig.Value;
			if (!serverConfig.EnablePrecomputedToolBlobs)
			{
				return;
			}

			// Parents every archive built by this pass, so a single trace shows where a multi-minute pass spent
			// its time and how much of the backlog it got through
			using TelemetrySpan span = _tracer.StartActiveSpan($"{nameof(ToolService)}.{nameof(TickAsync)}");

			IReadOnlyList<ToolDeploymentRef> pending = await _toolCollection.FindDeploymentsWithoutArchivesAsync(cancellationToken);

			// Forget failures for deployments which no longer need an archive, whether because one was built or
			// because the deployment is gone. Without this the table would grow for the lifetime of the process.
			HashSet<ToolDeploymentRef> pendingSet = new HashSet<ToolDeploymentRef>(pending);
			foreach (ToolDeploymentRef staleRef in _failures.Keys.Where(x => !pendingSet.Contains(x)))
			{
				_failures.TryRemove(staleRef, out _);
			}

			DateTime utcNow = _clock.UtcNow;
			List<ToolDeploymentRef> deploymentRefs = pending.Where(x => !_failures.TryGetValue(x, out FailureInfo? failure) || failure.RetryTimeUtc <= utcNow).ToList();
			if (deploymentRefs.Count == 0)
			{
				return;
			}

			_logger.LogInformation("Creating archives for {NumDeployments} tool deployment(s)", deploymentRefs.Count);

			ConcurrentQueue<(ToolDeploymentRef, ToolArchiveOutcome)> outcomes = new ConcurrentQueue<(ToolDeploymentRef, ToolArchiveOutcome)>();
			DateTime deadline = utcNow + MaxPassDuration;

			int maxConcurrency = Math.Max(1, serverConfig.PrecomputedToolBlobMaxConcurrency);
			span.SetAttribute("horde.tool.archive.num_pending", deploymentRefs.Count);
			span.SetAttribute("horde.tool.archive.max_concurrency", maxConcurrency);

			ParallelOptions options = new ParallelOptions { MaxDegreeOfParallelism = maxConcurrency, CancellationToken = cancellationToken };
			await Parallel.ForEachAsync(deploymentRefs, options, async (deploymentRef, innerCancellationToken) =>
			{
				// Leave the rest for the next pass rather than running the backlog to completion. Deployments
				// skipped here are not recorded at all, so they neither count as a failure nor lose their place.
				if (_clock.UtcNow < deadline)
				{
					outcomes.Enqueue((deploymentRef, await CreateArchiveAsync(deploymentRef, innerCancellationToken)));
				}
			});

			// Anchor the backoff on when the pass finished rather than when it started, since building archives
			// for a large tool can easily take longer than the delay being applied
			DateTime completedTime = _clock.UtcNow;
			foreach ((ToolDeploymentRef deploymentRef, ToolArchiveOutcome outcome) in outcomes)
			{
				RecordOutcome(deploymentRef, outcome, completedTime);
			}

			int remaining = deploymentRefs.Count - outcomes.Count;
			span.SetAttribute("horde.tool.archive.num_started", outcomes.Count);
			span.SetAttribute("horde.tool.archive.num_remaining", remaining);

			if (remaining > 0)
			{
				_logger.LogInformation("Ran out of time after {NumDeployments} archive(s); {NumRemaining} left for the next pass", outcomes.Count, remaining);
			}
		}

		async Task<ToolArchiveOutcome> CreateArchiveAsync(ToolDeploymentRef deploymentRef, CancellationToken cancellationToken)
		{
			// Building an archive is best effort, and one deployment which cannot produce one - a broken content
			// ref, a storage backend refusing writes - must not stop the rest of the pass from making progress.
			try
			{
				return await _toolCollection.TryCreateDeploymentArchiveAsync(deploymentRef, cancellationToken);
			}
			catch (OperationCanceledException)
			{
				throw;
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Unable to create archive for tool {ToolId} deployment {DeploymentId}; downloads will be assembled on demand", deploymentRef.ToolId, deploymentRef.DeploymentId);
				return ToolArchiveOutcome.Failed;
			}
		}

		void RecordOutcome(ToolDeploymentRef deploymentRef, ToolArchiveOutcome outcome, DateTime utcNow)
		{
			if (outcome == ToolArchiveOutcome.Failed)
			{
				FailureInfo failure = _failures.GetOrAdd(deploymentRef, _ => new FailureInfo());
				failure.Count++;
				failure.RetryTimeUtc = utcNow + GetRetryDelay(failure.Count);
			}
			else
			{
				_failures.TryRemove(deploymentRef, out _);
			}

			// Skipped just means there was nothing to do, which is the common case on a pass that races with
			// another server, and is not worth a data point of its own.
			if (outcome != ToolArchiveOutcome.Skipped)
			{
				_metrics.RecordArchive(outcome);
			}
		}

		static TimeSpan GetRetryDelay(int failureCount)
		{
			long ticks = s_minRetryDelay.Ticks << Math.Min(failureCount - 1, 8);
			return new TimeSpan(Math.Min(ticks, s_maxRetryDelay.Ticks));
		}
	}
}
