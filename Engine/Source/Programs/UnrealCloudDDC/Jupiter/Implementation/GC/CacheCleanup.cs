// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Diagnostics.Metrics;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common;
using Jupiter.Implementation.Blob;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;
using OpenTelemetry.Trace;

namespace Jupiter.Implementation
{
	public interface IRefCleanup
	{
		/// <summary>Returns the number of completed ref cleanup operations, including refs that were already missing.</summary>
		Task<int> Cleanup(CancellationToken cancellationToken);
	}

	public class RefLastAccessCleanup : IRefCleanup
	{
		private readonly IOptionsMonitor<GCSettings> _settings;
		private readonly IReferencesStore _referencesStore;
		private readonly IRefService _objectService;
		private readonly IBlobIndex _blobIndex;
		private readonly IRefService _refService;
		private readonly IReplicationLog _replicationLog;
		private readonly INamespacePolicyResolver _namespacePolicyResolver;
		private readonly Tracer _tracer;
		private readonly ILogger _logger;
		private readonly Gauge<long> _cleanupRefsConsidered;
		private readonly Counter<long> _cleanupOutcomes;
		private readonly Counter<long> _refsConsidered;
		private readonly Gauge<double> _cleanupLastDuration;
		private readonly KeyValuePair<string, object?>[] _consideredExpired;
		private readonly KeyValuePair<string, object?>[] _consideredUnfinalized;
		private readonly KeyValuePair<string, object?>[] _consideredFinalized;
		private readonly KeyValuePair<string, object?>[] _consideredMissing;
		private readonly KeyValuePair<string, object?>[] _consideredRecent;
		private readonly KeyValuePair<string, object?>[] _consideredLookupFailed;
		private readonly KeyValuePair<string, object?>[] _consideredCanceled;
		private readonly IOptionsMonitor<UnrealCloudDDCSettings> _cloudDDCSettings;

		public RefLastAccessCleanup(IOptionsMonitor<GCSettings> settings, IOptionsMonitor<UnrealCloudDDCSettings> cloudDDCSettings,
			IReferencesStore referencesStore, IRefService objectService, IBlobIndex blobIndex, IRefService refService,
			IReplicationLog replicationLog, INamespacePolicyResolver namespacePolicyResolver, Meter meter, Tracer tracer, ILogger<RefLastAccessCleanup> logger)
		{
			_settings = settings;
			_cloudDDCSettings = cloudDDCSettings;
			_referencesStore = referencesStore;
			_objectService = objectService;
			_blobIndex = blobIndex;
			_refService = refService;
			_replicationLog = replicationLog;
			_namespacePolicyResolver = namespacePolicyResolver;
			_tracer = tracer;
			_logger = logger;

			_cleanupRefsConsidered = meter.CreateGauge<long>("refs.considered");
			_cleanupOutcomes = meter.CreateCounter<long>("refs.cleanup");
			_refsConsidered = meter.CreateCounter<long>("refs.cleanup.considered");
			_cleanupLastDuration = meter.CreateGauge<double>("refs.cleanup.last_duration", "s");

			_consideredExpired = ConsideredTags("expired");
			_consideredUnfinalized = ConsideredTags("unfinalized");
			_consideredFinalized = ConsideredTags("finalized");
			_consideredMissing = ConsideredTags("missing");
			_consideredRecent = ConsideredTags("recent");
			_consideredLookupFailed = ConsideredTags("lookup_failed");
			_consideredCanceled = ConsideredTags("canceled");
			foreach (KeyValuePair<string, object?>[] tags in new[] { _consideredExpired, _consideredUnfinalized, _consideredFinalized, _consideredMissing, _consideredRecent, _consideredLookupFailed, _consideredCanceled })
			{
				_refsConsidered.Add(0, tags);
			}
		}

		private KeyValuePair<string, object?>[] ConsideredTags(string outcome)
		{
			return new[] { new KeyValuePair<string, object?>("store", _referencesStore.GetType().Name), new KeyValuePair<string, object?>("outcome", outcome) };
		}

		private bool ShouldGCNamespace(NamespaceId ns)
		{
			if (ns == INamespacePolicyResolver.JupiterInternalNamespace)
			{
				// do not apply our cleanup policies to the internal namespace
				return false;
			}

			try
			{
				NamespacePolicy policy = _namespacePolicyResolver.GetPoliciesForNs(ns);

				NamespacePolicy.StoragePoolGCMethod? gcMethod = policy.GcMethod;
				if (gcMethod == null)
				{
					gcMethod = _settings.CurrentValue.DefaultGCPolicy;
				}

				if (gcMethod == NamespacePolicy.StoragePoolGCMethod.LastAccess)
				{
					// only run for namespaces set to use last access tracking
					return true;
				}

				if (gcMethod == NamespacePolicy.StoragePoolGCMethod.Always)
				{
					// this is a old namespace that should be cleaned up
					return true;
				}
			}
			catch (NamespaceNotFoundException)
			{
				_logger.LogWarning("Unknown namespace {Namespace} when attempting to GC References. To opt in to deleting the old namespace add a policy for it with the GcMethod set to always", ns);
				return false;
			}

			return false;
		}

		public async Task<int> Cleanup(CancellationToken cancellationToken)
		{
			long startTimestamp = Stopwatch.GetTimestamp();
			string outcome = "failed";
			try
			{
				int completedCleanups = await CleanupRefsAsync(cancellationToken);
				outcome = "completed";
				return completedCleanups;
			}
			catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
			{
				outcome = "canceled";
				throw;
			}
			finally
			{
				_cleanupLastDuration.Record(Stopwatch.GetElapsedTime(startTimestamp).TotalSeconds, new KeyValuePair<string, object?>("outcome", outcome));
			}
		}

		private async Task<int> CleanupRefsAsync(CancellationToken cancellationToken)
		{
			int countOfCompletedCleanups = 0;
			int countOfFailedCleanups = 0;
			DateTime cutoffTime = DateTime.Now.AddSeconds(-1 * _settings.CurrentValue.LastAccessCutoff.TotalSeconds);
			long consideredCount = 0;
			DateTime cleanupStart = DateTime.Now;

			Task cleanupTrackedStateTask = _referencesStore.CleanupTrackedStateAsync();

			Task cleanupRefsTask = Parallel.ForEachAsync(_referencesStore.GetRecordsAsync(cancellationToken),
				new ParallelOptions
				{
					MaxDegreeOfParallelism = _settings.CurrentValue.OrphanRefMaxParallelOperations,
					CancellationToken = cancellationToken
				}, async (tuple, token) =>
				{
					(NamespaceId ns, BucketId bucket, RefId name, DateTime lastAccessTime) = tuple;

					if (!ShouldGCNamespace(ns))
					{
						return;
					}

					_logger.LogDebug(
						"Considering object in {Namespace} {Bucket} {Name} for deletion, was last updated {LastAccessTime}",
						ns, bucket, name, lastAccessTime);

					Interlocked.Increment(ref consideredCount);
					_cleanupRefsConsidered.Record(consideredCount, Array.Empty<KeyValuePair<string, object?>>());

					if (lastAccessTime < cutoffTime)
					{
						_refsConsidered.Add(1, _consideredExpired);
						_logger.LogInformation(
							"Attempting to delete object {Namespace} {Bucket} {Name} as it was last updated {LastAccessTime} which is older then {CutoffTime}",
							ns, bucket, name, lastAccessTime, cutoffTime);
					}
					// Allow recently accessed unfinalized refs to finish being written.
					else if (lastAccessTime < DateTime.Now.AddHours(-2))
					{
						RefRecord? refRecord;
						try
						{
							refRecord = await _referencesStore.TryGetAsync(ns, bucket, name, IReferencesStore.FieldFlags.None, IReferencesStore.OperationFlags.BypassCache | IReferencesStore.OperationFlags.ThrowOnIncompleteState, token);
						}
						catch (OperationCanceledException) when (token.IsCancellationRequested)
						{
							_refsConsidered.Add(1, _consideredCanceled);
							throw;
						}
						catch (Exception e)
						{
							Interlocked.Increment(ref countOfFailedCleanups);
							RecordOutcome("lookup", "failure");
							_refsConsidered.Add(1, _consideredLookupFailed);
							_logger.LogWarning(e, "Exception when checking finalization of record {Bucket} {Name} in {Namespace}", bucket, name, ns);
							return;
						}
						if (refRecord == null)
						{
							_refsConsidered.Add(1, _consideredMissing);
							return;
						}
						if (refRecord.IsFinalized)
						{
							_refsConsidered.Add(1, _consideredFinalized);
							return;
						}
						_refsConsidered.Add(1, _consideredUnfinalized);
						_logger.LogInformation("Deleting object {Namespace} {Bucket} {Name} as it is not finalized. Was last accessed at {LastAccessTime}", ns, bucket, name, lastAccessTime);
					}
					else
					{
						_refsConsidered.Add(1, _consideredRecent);
						return;
					}

					if (await CleanupRefAsync(ns, bucket, name, token))
					{
						Interlocked.Increment(ref countOfCompletedCleanups);
						RecordOutcome("delete", "completed");
					}
					else
					{
						Interlocked.Increment(ref countOfFailedCleanups);
						RecordOutcome("delete", "failure");
					}
				});

			Task cleanupTask = Task.WhenAll(cleanupRefsTask, cleanupTrackedStateTask);
			try
			{
				await cleanupTask;
			}
			catch
			{
				if (cleanupTask.Exception is { InnerExceptions.Count: > 1 } failures)
				{
					_logger.LogWarning(failures, "Multiple failures during refs cleanup");
				}
				throw;
			}

			TimeSpan cleanupDuration = DateTime.Now - cleanupStart;
			_logger.LogInformation(
				"Finished cleaning refs. Refs considered: {ConsideredCount} Cleanups completed: {CompletedCount} Failed: {FailedCount}. Cleanup took: {CleanupDuration}", consideredCount, countOfCompletedCleanups, countOfFailedCleanups, cleanupDuration);

			return countOfCompletedCleanups;
		}

		private void RecordOutcome(string operation, string outcome)
		{
			_cleanupOutcomes.Add(1, new KeyValuePair<string, object?>("operation", operation), new KeyValuePair<string, object?>("store", _referencesStore.GetType().Name), new KeyValuePair<string, object?>("outcome", outcome));
		}

		private async Task<bool> CleanupRefAsync(NamespaceId ns, BucketId bucket, RefId name, CancellationToken cancellationToken)
		{
			using TelemetrySpan scope = _tracer.StartActiveSpan("gc.ref")
				.SetAttribute("operation.name", "gc.ref")
				.SetAttribute("resource.name", $"{ns}:{bucket}.{name}")
				.SetAttribute("namespace", ns.ToString());
			// delete the old record from the ref refs

			try
			{
				if (_cloudDDCSettings.CurrentValue.EnableBucketStatsTracking)
				{
					ReferenceResolutionResult? resolution = await _objectService.TryGetReferencedBlobsAsync(ns, bucket, name, cancellationToken);
					if (resolution == null)
					{
						// Without the payload we cannot reconstruct the blob list. Report this limitation without per-ref warnings.
						RecordOutcome("bucket_stats", "unavailable");
					}
					if (resolution?.Summary.HasTraversalFailures == true)
					{
						RecordOutcome("bucket_stats", "unavailable");
						return false;
					}
					await _blobIndex.RemoveBlobFromBucketListAsync(ns, bucket, name, resolution == null ? new List<BlobId>() : new List<BlobId>(resolution.Blobs), cancellationToken);
				}

				bool deleted = await _refService.DeleteAsync(ns, bucket, name, cancellationToken);
				if (deleted && _settings.CurrentValue.WriteDeleteToReplicationLog)
				{
					// insert a delete event into the transaction log
					await _replicationLog.InsertDeleteEventAsync(ns, bucket, name, null);
				}
				return true;
			}
			catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
			{
				throw;
			}
			catch (Exception e)
			{
				_logger.LogWarning(e, "Exception when attempting to delete record {Bucket} {Name} in {Namespace}",
					bucket, name, ns);
			}

			return false;
		}
	}
}
