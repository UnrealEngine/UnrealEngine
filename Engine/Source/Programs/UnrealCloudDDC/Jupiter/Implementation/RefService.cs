// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Serialization;
using Jupiter.Common;
using Jupiter.Implementation.Blob;
using Jupiter.Utils;
using Microsoft.Extensions.Options;
using OpenTelemetry.Trace;

namespace Jupiter.Implementation
{
	public class ObjectService : IRefService
	{
		private readonly Counter<long> _refOutcomes;
		private readonly string _storeName;
		private readonly RequestTiming _requestTiming;
		private readonly IReferencesStore _referencesStore;
		private readonly IBlobService _blobService;
		private readonly IReferenceResolver _referenceResolver;
		private readonly IReplicationLog _replicationLog;
		private readonly IBlobIndex _blobIndex;
		private readonly ILastAccessTracker<LastAccessRecord> _lastAccessTracker;
		private readonly Tracer _tracer;
		private readonly IOptionsMonitor<UnrealCloudDDCSettings> _cloudDDCSettings;

		public ObjectService(RequestTiming requestTiming, IReferencesStore referencesStore, IBlobService blobService, IReferenceResolver referenceResolver, IReplicationLog replicationLog, IBlobIndex blobIndex, ILastAccessTracker<LastAccessRecord> lastAccessTracker, Tracer tracer, IOptionsMonitor<UnrealCloudDDCSettings> cloudDDCSettings, Meter meter)
		{
			_refOutcomes = meter.CreateCounter<long>("refs.outcomes");
			_storeName = referencesStore.GetType().Name;
			_requestTiming = requestTiming;
			_referencesStore = referencesStore;
			_blobService = blobService;
			_referenceResolver = referenceResolver;
			_replicationLog = replicationLog;
			_blobIndex = blobIndex;
			_lastAccessTracker = lastAccessTracker;
			_tracer = tracer;
			_cloudDDCSettings = cloudDDCSettings;
		}

		public Task<(RefRecord Record, BlobContents? Blob)?> TryGetAsync(NamespaceId ns, BucketId bucket, RefId key, string[]? fields = null, bool consistentRead = false, bool doLastAccessTracking = true, CancellationToken cancellationToken = default)
		{
			return GetInternalAsync(ns, bucket, key, fields, consistentRead, doLastAccessTracking, throwOnIncompleteState: false, cancellationToken);
		}

		private async Task<RefRecord?> LookupAsync(NamespaceId ns, BucketId bucket, RefId key, IReferencesStore.FieldFlags fields, IReferencesStore.OperationFlags flags, CancellationToken cancellationToken)
		{
			string outcome = "failure";
			try
			{
				RefRecord? record = await _referencesStore.TryGetAsync(ns, bucket, key, fields, flags, cancellationToken);
				outcome = record == null ? "missing" : "found";
				return record;
			}
			catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
			{
				outcome = "cancelled";
				throw;
			}
			finally
			{
				_refOutcomes.Add(1, new KeyValuePair<string, object?>("operation", "lookup"), new KeyValuePair<string, object?>("store", _storeName), new KeyValuePair<string, object?>("outcome", outcome));
			}
		}

		private async Task<(RefRecord Record, BlobContents? Blob)?> GetInternalAsync(NamespaceId ns, BucketId bucket, RefId key, string[]? fields, bool consistentRead, bool doLastAccessTracking, bool throwOnIncompleteState, CancellationToken cancellationToken)
		{
			// if no field filtering is being used we assume everything is needed
			IReferencesStore.FieldFlags flags = IReferencesStore.FieldFlags.All;
			if (fields != null)
			{
				// empty array means fetch all fields
				if (fields.Length == 0)
				{
					flags = IReferencesStore.FieldFlags.All;
				}
				else
				{
					flags = fields.Contains("payload")
						? IReferencesStore.FieldFlags.IncludePayload
						: IReferencesStore.FieldFlags.None;
				}
			}

			IReferencesStore.OperationFlags opFlags = IReferencesStore.OperationFlags.None;
			if (consistentRead)
			{
				opFlags |= IReferencesStore.OperationFlags.BypassCache;
			}

			if (throwOnIncompleteState)
			{
				opFlags |= IReferencesStore.OperationFlags.ThrowOnIncompleteState;
			}

			RefRecord? o;
			{
				using IDisposable? serverTimingScope = _requestTiming.CreateScope("ref.get", "Fetching Ref from DB");

				o = await LookupAsync(ns, bucket, key, flags, opFlags, cancellationToken);
			}

			if (o == null)
			{
				return null;
			}

			if (doLastAccessTracking)
			{
				_lastAccessTracker.TryTrackUsed(new LastAccessRecord(ns, bucket, key));
			}

			BlobContents? blobContents = null;
			if ((flags & IReferencesStore.FieldFlags.IncludePayload) != 0)
			{
				if (o.InlinePayload != null && o.InlinePayload.Length != 0)
				{
#pragma warning disable CA2000 // Dispose objects before losing scope , ownership is transfered to caller
					blobContents = new BlobContents(o.InlinePayload);
#pragma warning restore CA2000 // Dispose objects before losing scope
				}
				else
				{
					using IDisposable? serverTimingScope = _requestTiming.CreateScope("blob.get", "Downloading blob from store");

					blobContents = await _blobService.GetObjectAsync(ns, o.BlobIdentifier, cancellationToken: cancellationToken);
				}
			}

			return (o, blobContents);
		}

		public async Task<RefWriteResult> PutAsync(NamespaceId ns, BucketId bucket, RefId key, BlobId blobHash, CbObject payload, Action<BlobId>? onBlobFound = null, bool allowOverwrite = false, CancellationToken cancellationToken = default)
		{
			using IDisposable? serverTimingScope = _requestTiming.CreateScope("ref.put", "Inserting ref");

			bool hasReferences = HasAttachments(payload);

			// if we have no references we are always finalized, e.g. there are no referenced blobs to upload
			bool isFinalized = !hasReferences;

			// if inlining is enabled and the blob is small we inline it, use EnableForceSubmitRefBlobToBlobStore(false) to disable the backup submission into the blob store
			byte[] blobPayloadBytes = payload.GetView().ToArray();
			bool putIntoBlobStore = _cloudDDCSettings.CurrentValue.EnableForceSubmitRefBlobToBlobStore;
			bool inlineBlob = _cloudDDCSettings.CurrentValue.EnableInlineSmallBlobs;
			if (inlineBlob && blobPayloadBytes.LongLength > _cloudDDCSettings.CurrentValue.InlineBlobMaxSize)
			{
				// do not inline large blobs, instead put them into the blob store
				blobPayloadBytes = Array.Empty<byte>();
				putIntoBlobStore = true;
			}
			else if (!inlineBlob)
			{
				// if we are never inlining the blob then remove the payload bytes from the ref entry and just put them in the blob store
				blobPayloadBytes = Array.Empty<byte>();
				putIntoBlobStore = true;
			}

			// put the referenced blob into the blob store before commiting the ref, so that we can resolve it when writing the ref if needed
			if (putIntoBlobStore)
			{
				await _blobService.PutObjectAsync(ns, payload.GetView().ToArray(), blobHash, bucketHint: bucket, bypassCache: false, cancellationToken: cancellationToken);
			}

			await _referencesStore.PutAsync(ns, bucket, key, blobHash, blobPayloadBytes, isFinalized, cancellationToken: cancellationToken, allowOverwrite: allowOverwrite);

			return await DoFinalizeAsync(ns, bucket, key, blobHash, payload, onBlobFound, cancellationToken);
		}

		private bool HasAttachments(CbObject payload)
		{
			bool FieldHasAttachments(CbField field)
			{
				if (field.IsObject())
				{
					bool hasAttachment = HasAttachments(field.AsObject());
					if (hasAttachment)
					{
						return true;
					}
				}

				if (field.IsArray())
				{
					foreach (CbField subField in field.AsArray())
					{
						bool hasAttachment = FieldHasAttachments(subField);
						if (hasAttachment)
						{
							return true;
						}
					}
				}

				return field.IsAttachment();
			}

			return payload.Any(FieldHasAttachments);
		}

		public async Task<RefWriteResult> FinalizeAsync(NamespaceId ns, BucketId bucket, RefId key, BlobId blobHash, Action<BlobId>? onBlobFound = null, CancellationToken cancellationToken = default)
		{
			// finalize is intended to verify the state of the object in the db, so we bypass any caches to make sure the object we are working on is not stale
			(RefRecord o, BlobContents? blob) = await TryGetAsync(ns, bucket, key, consistentRead: true, cancellationToken: cancellationToken)
				?? throw new RefNotFoundException(ns, bucket, key);
			if (blob == null)
			{
				throw new InvalidOperationException("No blob when attempting to finalize");
			}

			await using BlobContents ownedBlob = blob;
			byte[] blobContents = await blob.Stream.ToByteArrayAsync(cancellationToken);
			CbObject payload = new CbObject(blobContents);

			if (!o.BlobIdentifier.Equals(blobHash))
			{
				throw new ObjectHashMismatchException(ns, bucket, key, blobHash, o.BlobIdentifier);
			}

			return await DoFinalizeAsync(ns, bucket, key, blobHash, payload, onBlobFound, cancellationToken);
		}

		private async Task<RefWriteResult> DoFinalizeAsync(NamespaceId ns, BucketId bucket, RefId key, BlobId blobHash, CbObject payload, Action<BlobId>? onBlobFound = null, CancellationToken cancellationToken = default)
		{
			using IDisposable? serverTimingScope = _requestTiming.CreateScope("ref.finalize", "Finalizing the ref");

			async Task AddRootStatsAsync()
			{
				if (_cloudDDCSettings.CurrentValue.EnableBucketStatsTracking)
				{
					await _blobIndex.AddBlobToBucketListAsync(ns, bucket, key, blobHash, payload.GetView().Length, cancellationToken);
				}
			}

			async Task AddStatsAsync(BlobId blobId, CancellationToken token)
			{
				onBlobFound?.Invoke(blobId);
				if (_cloudDDCSettings.CurrentValue.EnableBucketStatsTracking)
				{
					try
					{
						BlobMetadata metadata = await _blobService.GetObjectMetadataAsync(ns, blobId, token);
						await _blobIndex.AddBlobToBucketListAsync(ns, bucket, key, blobId, metadata.Length, token);
					}
					catch (BlobNotFoundException)
					{
						// A blob can disappear after resolution; preserve the existing best-effort stats update.
					}
				}
			}

			async Task<ReferenceResolutionSummary> IndexDependenciesAsync()
			{
				if (!HasAttachments(payload))
				{
					return ReferenceResolutionSummary.Complete;
				}
				using TelemetrySpan span = _tracer.StartActiveSpan("ObjectService.ResolveReferences").SetAttribute("operation.name", "ObjectService.ResolveReferences");
				ReferenceResolutionCollector collector = new();
				async IAsyncEnumerable<BlobId> FoundBlobsAsync([System.Runtime.CompilerServices.EnumeratorCancellation] CancellationToken token)
				{
					await foreach (ReferenceResolutionItem item in _referenceResolver.ResolveReferencesAsync(ns, payload, token).WithCancellation(token))
					{
						if (item.Kind == ReferenceResolutionKind.FoundBlob)
						{
							yield return item.Blob;
						}
						else
						{
							collector.Add(item);
						}
					}
				}
				await Parallel.ForEachAsync(FoundBlobsAsync(cancellationToken), new ParallelOptions { CancellationToken = cancellationToken, MaxDegreeOfParallelism = _cloudDDCSettings.CurrentValue.RefFinalizeResolveMaxParallel }, async (blobId, token) =>
				{
					Task indexTask = _blobIndex.AddRefToBlobsAsync(ns, bucket, key, new[] { blobId }, token);
					await Task.WhenAll(indexTask, AddStatsAsync(blobId, token));
				});
				return collector.ToSummary();
			}

			Task rootIndexTask = _blobIndex.AddRefToBlobsAsync(ns, bucket, key, new[] { blobHash }, cancellationToken);
			Task rootStatsTask = AddRootStatsAsync();
			Task<ReferenceResolutionSummary> resolutionTask = IndexDependenciesAsync();
			await Task.WhenAll(rootIndexTask, rootStatsTask, resolutionTask);
			ReferenceResolutionSummary summary = await resolutionTask;
			if (!summary.IsComplete)
			{
				return summary.ToWriteResult();
			}

			RefWriteResult result = await _referencesStore.FinalizeAsync(ns, bucket, key, blobHash, cancellationToken);
			if (result.IsComplete)
			{
				await _replicationLog.InsertAddEventAsync(ns, bucket, key, blobHash);
			}
			return result;
		}

		public IAsyncEnumerable<NamespaceId> GetNamespacesAsync(CancellationToken cancellationToken)
		{
			return _referencesStore.GetNamespacesAsync(cancellationToken);
		}

		public IAsyncEnumerable<BucketId> GetBucketsAsync(NamespaceId ns, CancellationToken cancellationToken = default)
		{
			return _referencesStore.GetBucketsAsync(ns, cancellationToken);
		}

		public async Task<bool> DeleteAsync(NamespaceId ns, BucketId bucket, RefId key, CancellationToken cancellationToken)
		{
			RefRecord? refRecord = await LookupAsync(ns, bucket, key, IReferencesStore.FieldFlags.None, IReferencesStore.OperationFlags.BypassCache | IReferencesStore.OperationFlags.ThrowOnIncompleteState, cancellationToken);
			if (refRecord != null)
			{
				await _blobIndex.RemoveReferencesAsync(ns, refRecord.BlobIdentifier, new List<BaseBlobReference> { new RefBlobReference(refRecord.BlobIdentifier, bucket, key) }, cancellationToken);
			}
			// Delete even when the ref is absent so the store also removes any stale access tracking.
			bool deleted = await _referencesStore.DeleteAsync(ns, bucket, key, cancellationToken);
			// Preserve the reported count for an absent lookup, even when the store acknowledges every delete.
			return refRecord != null && deleted;
		}

		public Task<long> DropNamespaceAsync(NamespaceId ns, CancellationToken cancellationToken)
		{
			return _referencesStore.DropNamespaceAsync(ns, cancellationToken);
		}

		public Task<long> DeleteBucketAsync(NamespaceId ns, BucketId bucket, CancellationToken cancellationToken)
		{
			return _referencesStore.DeleteBucketAsync(ns, bucket, cancellationToken);
		}

		public async Task<bool> ExistsAsync(NamespaceId ns, BucketId bucket, RefId key, bool throwOnIncompleteState = false, CancellationToken cancellationToken = default)
		{
			try
			{
				// the incomplete state exception is deliberately not caught below - the whole point is that the caller sees
				// it rather than a false "does not exist"
				return await GetInternalAsync(ns, bucket, key, new string[] { "name" }, consistentRead: true, doLastAccessTracking: false, throwOnIncompleteState: throwOnIncompleteState, cancellationToken: cancellationToken) != null;
			}
			catch (NamespaceNotFoundException)
			{
				return false;
			}
			catch (BlobNotFoundException)
			{
				return false;
			}
		}

		public async Task<ReferenceResolutionResult?> TryGetReferencedBlobsAsync(NamespaceId ns, BucketId bucket, RefId name, CancellationToken cancellationToken = default)
		{
			byte[] blob;
			RefRecord? o = await LookupAsync(ns, bucket, name, IReferencesStore.FieldFlags.IncludePayload, IReferencesStore.OperationFlags.None, cancellationToken);
			if (o == null)
			{
				return null;
			}
			if (o.InlinePayload != null && o.InlinePayload.Length != 0)
			{
				blob = o.InlinePayload;
			}
			else
			{
				await using BlobContents blobContents = await _blobService.GetObjectAsync(ns, o.BlobIdentifier, cancellationToken: cancellationToken);
				blob = await blobContents.Stream.ToByteArrayAsync(cancellationToken);
			}

			CbObject cbObject = new CbObject(blob);

			return await _referenceResolver.ResolveReferencesToListAsync(ns, cbObject, cancellationToken);
		}

		public Task UpdateTTL(NamespaceId ns, BucketId bucket, RefId refId, uint ttl, CancellationToken cancellationToken = default)
		{
			return _referencesStore.UpdateTTL(ns, bucket, refId, ttl, cancellationToken);
		}
	}
}
