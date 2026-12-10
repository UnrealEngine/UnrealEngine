// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Serialization;
using Jupiter.Common;

namespace Jupiter.Implementation
{
	public interface IRefService
	{
		/// <summary>Returns null when the ref is absent; the caller owns any returned blob contents.</summary>
		Task<(RefRecord Record, BlobContents? Blob)?> TryGetAsync(NamespaceId ns, BucketId bucket, RefId key, string[]? fields = null, bool consistentRead = false, bool doLastAccessTracking = true, CancellationToken cancellationToken = default);

		Task<RefWriteResult> PutAsync(NamespaceId ns, BucketId bucket, RefId key, BlobId blobHash, CbObject payload, Action<BlobId>? onBlobFound = null, bool allowOverwrite = false, CancellationToken cancellationToken = default);
		Task<RefWriteResult> FinalizeAsync(NamespaceId ns, BucketId bucket, RefId key, BlobId blobHash, Action<BlobId>? onBlobFound = null, CancellationToken cancellationToken = default);

		IAsyncEnumerable<NamespaceId> GetNamespacesAsync(CancellationToken cancellationToken = default);
		IAsyncEnumerable<BucketId> GetBucketsAsync(NamespaceId ns, CancellationToken cancellationToken = default);

		/// <summary>Deletes the ref and stale tracking even on a miss; returns true when a ref was observed and the store reports deletion.</summary>
		Task<bool> DeleteAsync(NamespaceId ns, BucketId bucket, RefId key, CancellationToken cancellationToken = default);
		Task<long> DropNamespaceAsync(NamespaceId ns, CancellationToken cancellationToken = default);
		Task<long> DeleteBucketAsync(NamespaceId ns, BucketId bucket, CancellationToken cancellationToken = default);

		/// <summary>
		/// Checks whether a ref exists. <paramref name="throwOnIncompleteState"/> makes a store that knows its own state is
		/// incomplete raise rather than answer false - for the blob GC, where "could not read the log" read as "the ref is
		/// gone" deletes live blobs.
		/// </summary>
		Task<bool> ExistsAsync(NamespaceId ns, BucketId bucket, RefId key, bool throwOnIncompleteState = false, CancellationToken cancellationToken = default);
		/// <summary>Returns null when the ref is absent, otherwise found dependencies and the completed resolution summary.</summary>
		Task<ReferenceResolutionResult?> TryGetReferencedBlobsAsync(NamespaceId ns, BucketId bucket, RefId key, CancellationToken cancellationToken = default);
		Task UpdateTTL(NamespaceId ns, BucketId bucket, RefId refId, uint ttl, CancellationToken cancellationToken = default);
	}

	public class ObjectHashMismatchException : Exception
	{
		public ObjectHashMismatchException(NamespaceId ns, BucketId bucket, RefId name, BlobId suppliedHash, BlobId actualHash) : base($"Object {name} in bucket {bucket} and namespace {ns} did not reference hash {suppliedHash} was referencing {actualHash}")
		{
		}
	}
}
