// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common;
using Jupiter.DataStore;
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
		private readonly IReferencesStore _datastoreReferenceStore;
		private readonly Func<string, Func<Task>, Task> _runBackgroundTask;

		public GalileoReferencesStore(IServiceProvider provider, IOptionsMonitor<GalileoSettings> settings, ILogger<GalileoReferencesStore> logger)
			: this(ActivatorUtilities.CreateInstance<ScyllaReferencesStore>(provider), ActivatorUtilities.CreateInstance<DataStoreReferencesStore>(provider), settings, logger, provider.GetRequiredService<GalileoRepairTelemetry>(), requestPolicy: provider.GetRequiredService<DataStoreRequestPolicy>())
		{
		}

		internal GalileoReferencesStore(IReferencesStore scyllaReferenceStore, IReferencesStore datastoreReferenceStore, IOptionsMonitor<GalileoSettings> settings, ILogger<GalileoReferencesStore> logger, GalileoRepairTelemetry telemetry, Func<string, Func<Task>, Task>? runBackgroundTask = null, DataStoreRequestPolicy? requestPolicy = null)
		{
			_requestPolicy = requestPolicy;
			_settings = settings;
			_logger = logger;
			_telemetry = telemetry;
			_scyllaReferenceStore = scyllaReferenceStore;
			_datastoreReferenceStore = datastoreReferenceStore;
			_runBackgroundTask = runBackgroundTask ?? BackgroundTask.Run;
		}

		public async Task<RefRecord?> TryGetAsync(NamespaceId ns, BucketId bucket, RefId key, IReferencesStore.FieldFlags fieldFlags, IReferencesStore.OperationFlags opFlags, CancellationToken cancellationToken = default)
		{
			if (_requestPolicy?.UseDataStore == true)
			{
				return await _datastoreReferenceStore.TryGetAsync(ns, bucket, key, fieldFlags, opFlags, cancellationToken);
			}

			Task<RefRecord?>? datastoreGet = _settings.CurrentValue.WriteOnly ? null : _datastoreReferenceStore.TryGetAsync(ns, bucket, key, fieldFlags, opFlags, cancellationToken);
			RefRecord? refRecord = null;
			try
			{
				refRecord = await _scyllaReferenceStore.TryGetAsync(ns, bucket, key, fieldFlags, opFlags, cancellationToken);
			}
			finally
			{
				// Observe every started comparison, including when Scylla is missing or unavailable.
				if (datastoreGet != null)
				{
					await CompareAsync(datastoreGet, refRecord);
				}
			}
			return refRecord;

			async Task CompareAsync(Task<RefRecord?> read, RefRecord? authoritativeRecord)
			{
				try
				{
					RefRecord? datastoreRecord = await read;
					if (authoritativeRecord == null)
					{
						return;
					}
					if (datastoreRecord == null || !authoritativeRecord.BlobIdentifier.Equals(datastoreRecord.BlobIdentifier))
					{
						_telemetry.RecordMismatch("ref", ns);
						if (_settings.CurrentValue.Repair)
						{
							RepairInBackground(ns, bucket, key, authoritativeRecord);
						}
					}
					else if (authoritativeRecord.IsFinalized && !datastoreRecord.IsFinalized && _settings.CurrentValue.Repair)
					{
						RepairInBackground(ns, bucket, key, authoritativeRecord, finalizeOnly: true);
					}
				}
				catch (PartitionStateIncompleteException e)
				{
					_logger.LogWarning(e, "Datastore state was incomplete when reading {Ref} in {Namespace} and {Bucket}, skipping the comparison against scylla", key, ns, bucket);
				}
				catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
				{
					// Cancellation is expected and can be ignored for the datastore comparison.
				}
				catch (Exception e)
				{
					_logger.LogError(e, "Unhandled exception from datastore reference store, this will be ignored.");
				}
			}
		}

		private void RepairInBackground(NamespaceId ns, BucketId bucket, RefId key, RefRecord refRecord, bool finalizeOnly = false)
		{
			// Capture the Scylla state before returning the mutable record to the caller.
			// Retain inline payloads; blob stores are responsible for migrating external payloads.
			byte[] payload = !finalizeOnly && refRecord.InlinePayload is byte[] inlinePayload ? inlinePayload.AsSpan().ToArray() : Array.Empty<byte>();
			BlobId blobIdentifier = refRecord.BlobIdentifier;
			bool isFinalized = refRecord.IsFinalized;
			RunRepairInBackground(ns, bucket, key, async () =>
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

		private void RepairFromScyllaInBackground(NamespaceId ns, BucketId bucket, RefId key)
		{
			RunRepairInBackground(ns, bucket, key, async () =>
			{
				// A finalize request contains only a hash; repair from the current authoritative payload and state.
				RefRecord? refRecord = await _scyllaReferenceStore.TryGetAsync(ns, bucket, key, IReferencesStore.FieldFlags.IncludePayload, IReferencesStore.OperationFlags.BypassCache, CancellationToken.None);
				if (refRecord != null)
				{
					await _datastoreReferenceStore.PutAsync(ns, bucket, key, refRecord.BlobIdentifier, refRecord.InlinePayload ?? Array.Empty<byte>(), refRecord.IsFinalized, allowOverwrite: true, cancellationToken: CancellationToken.None);
				}
			});
		}

		private void RunRepairInBackground(NamespaceId ns, BucketId bucket, RefId key, Func<Task> repair)
		{
			_ = _runBackgroundTask("galileo.repair.ref", async () =>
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
						RepairFromScyllaInBackground(ns, bucket, key);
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

		public Task<bool> DeleteAsync(NamespaceId ns, BucketId bucket, RefId key, CancellationToken cancellationToken = default)
		{
			return (_requestPolicy?.UseDataStore == true ? _datastoreReferenceStore : _scyllaReferenceStore).DeleteAsync(ns, bucket, key, cancellationToken);
		}

		public Task<long> DropNamespaceAsync(NamespaceId ns, CancellationToken cancellationToken = default)
		{
			return _scyllaReferenceStore.DropNamespaceAsync(ns, cancellationToken);
		}

		public Task<long> DeleteBucketAsync(NamespaceId ns, BucketId bucket, CancellationToken cancellationToken = default)
		{
			return _scyllaReferenceStore.DeleteBucketAsync(ns, bucket, cancellationToken);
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
