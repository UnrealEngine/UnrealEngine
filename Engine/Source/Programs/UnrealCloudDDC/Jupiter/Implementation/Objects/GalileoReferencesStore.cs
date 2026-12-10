// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common;
using Jupiter.Implementation.Objects;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;

namespace Jupiter.Implementation
{
	/// <summary>
	/// Temporary storage layer for coordinating data between scylla and data store
	/// </summary>
	public class GalileoReferencesStore : IReferencesStore
	{
		private readonly DataStoreRequestPolicy? _requestPolicy;
		private readonly IOptionsMonitor<GalileoSettings> _settings;
		private readonly ILogger<GalileoReferencesStore> _logger;
		private readonly GalileoRepairTelemetry _telemetry;
		private readonly IReferencesStore _scyllaReferenceStore;
		private readonly IReferencesStore _scyllaComparisonStore;
		private readonly IReferencesStore _datastoreReferenceStore;
		private readonly Func<string, Func<Task>, Task> _runBackgroundTask;
		// Guards pending repairs, repair candidates (including Invalidated), and active deletes.
		private readonly object _repairLock = new();
		private readonly Dictionary<Task, (NamespaceId Namespace, BucketId Bucket, RefId Key)> _pendingRepairs = new();
		private readonly HashSet<RepairCandidate> _repairCandidates = new();
		private readonly List<DeleteScope> _activeDeletes = new();

		public GalileoReferencesStore(IServiceProvider provider, IOptionsMonitor<GalileoSettings> settings, ILogger<GalileoReferencesStore> logger)
			: this(CreateScyllaStore(provider), ActivatorUtilities.CreateInstance<DataStoreReferencesStore>(provider), settings, logger, provider.GetRequiredService<GalileoRepairTelemetry>(), requestPolicy: provider.GetRequiredService<DataStoreRequestPolicy>())
		{
		}

		internal GalileoReferencesStore(IReferencesStore scyllaReferenceStore, IReferencesStore datastoreReferenceStore, IOptionsMonitor<GalileoSettings> settings, ILogger<GalileoReferencesStore> logger, GalileoRepairTelemetry telemetry, Func<string, Func<Task>, Task>? runBackgroundTask = null, DataStoreRequestPolicy? requestPolicy = null)
		{
			_requestPolicy = requestPolicy;
			_settings = settings;
			_logger = logger;
			_telemetry = telemetry;
			_scyllaReferenceStore = scyllaReferenceStore;
			// A process-local cache must not supply the authoritative comparison or repair state.
			_scyllaComparisonStore = scyllaReferenceStore is MemoryCachedReferencesStore cached ? cached.GetUnderlyingStore() : scyllaReferenceStore;
			_datastoreReferenceStore = datastoreReferenceStore;
			_runBackgroundTask = runBackgroundTask ?? BackgroundTask.Run;
		}

		internal IReferencesStore ScyllaStore => _scyllaComparisonStore;

		private static IReferencesStore CreateScyllaStore(IServiceProvider provider)
		{
			IReferencesStore store = ActivatorUtilities.CreateInstance<ScyllaReferencesStore>(provider);
			MemoryCacheReferencesSettings settings = provider.GetRequiredService<IOptionsMonitor<MemoryCacheReferencesSettings>>().CurrentValue;
			return settings.Enabled ? ActivatorUtilities.CreateInstance<MemoryCachedReferencesStore>(provider, store) : store;
		}

		public async Task<RefRecord?> TryGetAsync(NamespaceId ns, BucketId bucket, RefId key, IReferencesStore.FieldFlags fieldFlags, IReferencesStore.OperationFlags opFlags, CancellationToken cancellationToken = default)
		{
			if (_requestPolicy?.UseDataStore == true)
			{
				return await _datastoreReferenceStore.TryGetAsync(ns, bucket, key, fieldFlags, opFlags, cancellationToken);
			}

			GalileoSettings settings = _settings.CurrentValue;
			if (settings.WriteOnly && !settings.ReadFromDataStore)
			{
				return await _scyllaReferenceStore.TryGetAsync(ns, bucket, key, fieldFlags, opFlags, cancellationToken);
			}

			using RepairCandidate candidate = BeginRepairCandidate(ns, bucket, key);
			using CancellationTokenSource pending = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
			Task<(RefRecord? Value, bool Succeeded)> comparison = ReadComparisonAsync();
			RefRecord? result;
			try
			{
				result = settings.ReadFromDataStore
					? await _datastoreReferenceStore.TryGetAsync(ns, bucket, key, fieldFlags, opFlags, pending.Token)
					: await _scyllaComparisonStore.TryGetAsync(ns, bucket, key, fieldFlags, opFlags, pending.Token);
			}
			catch
			{
				await pending.CancelAsync();
				await comparison;
				throw;
			}
			(RefRecord? comparisonRecord, bool compared) = await comparison;
			if (settings.ReadFromDataStore)
			{
				cancellationToken.ThrowIfCancellationRequested();
			}
			RefRecord? scyllaRecord = settings.ReadFromDataStore ? comparisonRecord : result;
			RefRecord? datastoreRecord = settings.ReadFromDataStore ? result : comparisonRecord;

			if (compared && scyllaRecord != null)
			{
				if (datastoreRecord == null || !scyllaRecord.BlobIdentifier.Equals(datastoreRecord.BlobIdentifier))
				{
					_telemetry.RecordMismatch("ref", ns);
					if (settings.Repair)
					{
						if (fieldFlags.HasFlag(IReferencesStore.FieldFlags.IncludePayload))
						{
							RepairInBackground(ns, bucket, key, scyllaRecord, candidate);
						}
						else
						{
							RepairFromScyllaInBackground(ns, bucket, key, candidate);
						}
					}
				}
				else if (scyllaRecord.IsFinalized != datastoreRecord.IsFinalized)
				{
					if (settings.ReadFromDataStore)
					{
						_telemetry.RecordMismatch("ref", ns);
					}
					if (scyllaRecord.IsFinalized && settings.Repair)
					{
						RepairInBackground(ns, bucket, key, scyllaRecord, candidate, finalizeOnly: true);
					}
				}
			}
			else if (compared && settings.ReadFromDataStore && datastoreRecord != null)
			{
				// Scylla has no source record to copy; do not turn a comparison read into a deletion.
				_telemetry.RecordMismatch("ref", ns);
			}
			return result;

			async Task<(RefRecord? Value, bool Succeeded)> ReadComparisonAsync()
			{
				try
				{
					RefRecord? value = settings.ReadFromDataStore
						? await _scyllaComparisonStore.TryGetAsync(ns, bucket, key, fieldFlags, opFlags, pending.Token)
						: await _datastoreReferenceStore.TryGetAsync(ns, bucket, key, fieldFlags, opFlags, pending.Token);
					return (value, true);
				}
				catch (OperationCanceledException) when (pending.IsCancellationRequested)
				{
					return (null, false);
				}
				catch (Exception exception)
				{
					_logger.LogError(exception, "Unable to read {Store} for Galileo comparison, skipping comparison and repair.", settings.ReadFromDataStore ? "Scylla" : "DataStore");
					return (null, false);
				}
			}
		}

		private void RepairInBackground(NamespaceId ns, BucketId bucket, RefId key, RefRecord refRecord, RepairCandidate candidate, bool finalizeOnly = false)
		{
			// Capture the Scylla state before returning the mutable record to the caller.
			// Retain inline payloads; blob stores are responsible for migrating external payloads.
			byte[] payload = !finalizeOnly && refRecord.InlinePayload is byte[] inlinePayload ? inlinePayload.AsSpan().ToArray() : Array.Empty<byte>();
			BlobId blobIdentifier = refRecord.BlobIdentifier;
			bool isFinalized = refRecord.IsFinalized;
			RunRepairInBackground(ns, bucket, key, candidate, async () =>
			{
				if (finalizeOnly)
				{
					// Preserve mutation and freshness, and reject a different payload observed by finalization.
					await _datastoreReferenceStore.FinalizeAsync(ns, bucket, key, blobIdentifier, CancellationToken.None);
				}
				else
				{
					await _datastoreReferenceStore.PutAsync(ns, bucket, key, blobIdentifier, payload, isFinalized, allowOverwrite: true, cancellationToken: CancellationToken.None);
				}
			});
		}

		private void RepairFromScyllaInBackground(NamespaceId ns, BucketId bucket, RefId key, RepairCandidate candidate)
		{
			RunRepairInBackground(ns, bucket, key, candidate, async () =>
			{
				// Metadata-only reads do not contain the inline bytes needed for a replacement.
				RefRecord? refRecord = await _scyllaComparisonStore.TryGetAsync(ns, bucket, key, IReferencesStore.FieldFlags.IncludePayload, IReferencesStore.OperationFlags.BypassCache, CancellationToken.None);
				if (refRecord != null)
				{
					await _datastoreReferenceStore.PutAsync(ns, bucket, key, refRecord.BlobIdentifier, refRecord.InlinePayload ?? Array.Empty<byte>(), refRecord.IsFinalized, allowOverwrite: true, cancellationToken: CancellationToken.None);
				}
			});
		}

		private void RunRepairInBackground(NamespaceId ns, BucketId bucket, RefId key, RepairCandidate candidate, Func<Task> repair)
		{
			TaskCompletionSource completed = new(TaskCreationOptions.RunContinuationsAsynchronously);
			lock (_repairLock)
			{
				if (candidate.Invalidated)
				{
					return;
				}
				_pendingRepairs.Add(completed.Task, (ns, bucket, key));
			}
			_ = RunAsync();

			async Task RunAsync()
			{
				try
				{
					await _runBackgroundTask("galileo.repair.ref", async () =>
					{
						try
						{
							// The repair must not be cancelled when the request completes or disconnects.
							_telemetry.RecordAttempt("ref", ns);
							await repair();
							_telemetry.RecordCompleted("ref", ns, success: true);
						}
						catch (Exception e)
						{
							_telemetry.RecordCompleted("ref", ns, success: false);
							_logger.LogError(e, "Unhandled exception from datastore reference store while repairing {Ref} in {Namespace} and {Bucket}, this ref will be ignored.", key, ns, bucket);
						}
					});
				}
				catch (Exception e)
				{
					_logger.LogError(e, "Unable to schedule datastore reference repair for {Ref} in {Namespace} and {Bucket}.", key, ns, bucket);
				}
				finally
				{
					lock (_repairLock)
					{
						_pendingRepairs.Remove(completed.Task);
						completed.SetResult();
					}
				}
			}
		}

		public async Task PutAsync(NamespaceId ns, BucketId bucket, RefId key, BlobId blobHash, byte[] blob, bool isFinalized, bool allowOverwrite = false, CancellationToken cancellationToken = default)
		{
			if (_requestPolicy?.UseDataStore == true)
			{
				await _datastoreReferenceStore.PutAsync(ns, bucket, key, blobHash, blob, isFinalized, allowOverwrite, cancellationToken);
				return;
			}

			// forward all writes to datastore but keep everything in scylla as well so that we can read from there
			// write to scylla first so that any conflicting writes reported by scylla takes president, reduces noise when data store detects conflicts
			await _scyllaReferenceStore.PutAsync(ns, bucket, key, blobHash, blob, isFinalized, allowOverwrite, cancellationToken);

			try
			{
				await _datastoreReferenceStore.PutAsync(ns, bucket, key, blobHash, blob, isFinalized, allowOverwrite, cancellationToken);
			}
			catch (RefAlreadyExistsException e)
			{
				_logger.LogWarning(e, "Ref already existed in datastore but was different. Indicates replication mismatch.");
			}
			catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
			{
				// Cancellation is expected and can be ignored for the datastore operation.
			}
			catch (Exception e)
			{
				_logger.LogError(e, "Unhandled exception from datastore reference store, this will be ignored.");
			}
		}

		public async Task<RefWriteResult> FinalizeAsync(NamespaceId ns, BucketId bucket, RefId key, BlobId blobIdentifier, CancellationToken cancellationToken = default)
		{
			if (_requestPolicy?.UseDataStore == true)
			{
				return await _datastoreReferenceStore.FinalizeAsync(ns, bucket, key, blobIdentifier, cancellationToken);
			}

			using RepairCandidate candidate = BeginRepairCandidate(ns, bucket, key);
			Task<RefWriteResult> datastoreFinalize = _datastoreReferenceStore.FinalizeAsync(ns, bucket, key, blobIdentifier, cancellationToken);
			bool scyllaFinalized = false;
			try
			{
				// Scylla remains authoritative, including when the comparison store cannot finalize.
				RefWriteResult result = await _scyllaReferenceStore.FinalizeAsync(ns, bucket, key, blobIdentifier, cancellationToken);
				scyllaFinalized = result.IsComplete;
				return result;
			}
			finally
			{
				try
				{
					RefWriteResult secondaryResult = await datastoreFinalize;
					if (!secondaryResult.IsComplete)
					{
						_logger.LogWarning("Datastore reference finalization reported {NeedsCount} missing dependencies.", secondaryResult.Needs.Length);
					}
				}
				catch (ObjectHashMismatchException)
				{
					_telemetry.RecordMismatch("ref", ns);
					if (scyllaFinalized && _settings.CurrentValue.Repair)
					{
						RepairFromScyllaInBackground(ns, bucket, key, candidate);
					}
				}
				catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
				{
					// Preserve the secondary store's cancellation policy.
				}
				catch (Exception e)
				{
					_logger.LogError(e, "Unhandled exception from datastore reference store, this will be ignored.");
				}
			}
		}

		public Task<DateTime?> GetLastAccessTimeAsync(NamespaceId ns, BucketId bucket, RefId key, CancellationToken cancellationToken = default)
		{
			return _scyllaReferenceStore.GetLastAccessTimeAsync(ns, bucket, key, cancellationToken);
		}

		public Task UpdateLastAccessTimeAsync(NamespaceId ns, BucketId bucket, RefId key, DateTime newLastAccessTime, CancellationToken cancellationToken = default)
		{
			return _scyllaReferenceStore.UpdateLastAccessTimeAsync(ns, bucket, key, newLastAccessTime, cancellationToken);
		}

		public IAsyncEnumerable<(NamespaceId, BucketId, RefId, DateTime)> GetRecordsAsync(CancellationToken cancellationToken = default)
		{
			return _scyllaReferenceStore.GetRecordsAsync(cancellationToken);
		}

		public IAsyncEnumerable<(NamespaceId, BucketId, RefId)> GetRecordsWithoutAccessTimeAsync(CancellationToken cancellationToken = default)
		{
			return _scyllaReferenceStore.GetRecordsWithoutAccessTimeAsync(cancellationToken);
		}

		public IAsyncEnumerable<NamespaceId> GetNamespacesAsync(CancellationToken cancellationToken = default)
		{
			return _scyllaReferenceStore.GetNamespacesAsync(cancellationToken);
		}

		public IAsyncEnumerable<BucketId> GetBucketsAsync(NamespaceId ns, CancellationToken cancellationToken = default)
		{
			return _scyllaReferenceStore.GetBucketsAsync(ns, cancellationToken);
		}

		public async Task<bool> DeleteAsync(NamespaceId ns, BucketId bucket, RefId key, CancellationToken cancellationToken = default)
		{
			if (_requestPolicy?.UseDataStore == true)
			{
				return await _datastoreReferenceStore.DeleteAsync(ns, bucket, key, cancellationToken);
			}

			(DeleteScope scope, Task repairs) = BeginDelete(ns, bucket, key);
			try
			{
				await repairs.WaitAsync(cancellationToken);
				bool deleted = await _scyllaReferenceStore.DeleteAsync(ns, bucket, key, cancellationToken);
				await _datastoreReferenceStore.DeleteAsync(ns, bucket, key, cancellationToken);
				return deleted;
			}
			finally
			{
				EndDelete(scope);
			}
		}

		public async Task<long> DropNamespaceAsync(NamespaceId ns, CancellationToken cancellationToken = default)
		{
			if (_requestPolicy?.UseDataStore == true)
			{
				return await _scyllaReferenceStore.DropNamespaceAsync(ns, cancellationToken);
			}

			(DeleteScope scope, Task repairs) = BeginDelete(ns);
			try
			{
				await repairs.WaitAsync(cancellationToken);
				long deleted = await _scyllaReferenceStore.DropNamespaceAsync(ns, cancellationToken);
				await _datastoreReferenceStore.DropNamespaceAsync(ns, cancellationToken);
				return deleted;
			}
			finally
			{
				EndDelete(scope);
			}
		}

		public async Task<long> DeleteBucketAsync(NamespaceId ns, BucketId bucket, CancellationToken cancellationToken = default)
		{
			if (_requestPolicy?.UseDataStore == true)
			{
				return await _scyllaReferenceStore.DeleteBucketAsync(ns, bucket, cancellationToken);
			}

			(DeleteScope scope, Task repairs) = BeginDelete(ns, bucket);
			try
			{
				await repairs.WaitAsync(cancellationToken);
				long deleted = await _scyllaReferenceStore.DeleteBucketAsync(ns, bucket, cancellationToken);
				await _datastoreReferenceStore.DeleteBucketAsync(ns, bucket, cancellationToken);
				return deleted;
			}
			finally
			{
				EndDelete(scope);
			}
		}

		private RepairCandidate BeginRepairCandidate(NamespaceId ns, BucketId bucket, RefId key)
		{
			lock (_repairLock)
			{
				RepairCandidate candidate = new(this, ns, bucket, key);
				candidate.Invalidated = _activeDeletes.Any(scope => scope.Contains(ns, bucket, key));
				_repairCandidates.Add(candidate);
				return candidate;
			}
		}

		private (DeleteScope Scope, Task Repairs) BeginDelete(NamespaceId ns, BucketId? bucket = null, RefId? key = null)
		{
			lock (_repairLock)
			{
				DeleteScope scope = new(ns, bucket, key);
				_activeDeletes.Add(scope);
				foreach (RepairCandidate candidate in _repairCandidates)
				{
					if (scope.Contains(candidate.Namespace, candidate.Bucket, candidate.Key))
					{
						candidate.Invalidated = true;
					}
				}
				Task repairs = Task.WhenAll(_pendingRepairs.Where(repair => scope.Contains(repair.Value.Namespace, repair.Value.Bucket, repair.Value.Key)).Select(repair => repair.Key));
				return (scope, repairs);
			}
		}

		private void EndDelete(DeleteScope scope)
		{
			lock (_repairLock)
			{
				_activeDeletes.Remove(scope);
			}
		}

		private sealed record DeleteScope(NamespaceId Namespace, BucketId? Bucket, RefId? Key)
		{
			public bool Contains(NamespaceId ns, BucketId bucket, RefId key) => Namespace.Equals(ns)
				&& (Bucket == null || Bucket.Value.Equals(bucket)) && (Key == null || Key.Value.Equals(key));
		}

		// Lives only for the read/finalize operation; Invalidated and membership are guarded by _repairLock.
		private sealed class RepairCandidate(GalileoReferencesStore owner, NamespaceId ns, BucketId bucket, RefId key) : IDisposable
		{
			public NamespaceId Namespace { get; } = ns;
			public BucketId Bucket { get; } = bucket;
			public RefId Key { get; } = key;
			public bool Invalidated { get; set; }

			public void Dispose()
			{
				lock (owner._repairLock)
				{
					owner._repairCandidates.Remove(this);
				}
			}
		}

		public Task UpdateTTL(NamespaceId ns, BucketId bucket, RefId refId, uint ttl, CancellationToken cancellationToken = default)
		{
			return _scyllaReferenceStore.UpdateTTL(ns, bucket, refId, ttl, cancellationToken);
		}

		public Task CleanupTrackedStateAsync()
		{
			return _scyllaReferenceStore.CleanupTrackedStateAsync();
		}
	}
}
