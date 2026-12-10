// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common;
using Microsoft.Extensions.Caching.Memory;
using Microsoft.Extensions.Options;

namespace Jupiter.Implementation
{
	public class MemoryCachedContentIdStore : IContentIdStore
	{
		private readonly DataStoreRequestPolicy? _requestPolicy;
		private readonly IContentIdStore _actualContentIdStore;
		private readonly object _cacheLock = new();
		private long _cacheVersion;
		private readonly ConcurrentDictionary<NamespaceId, MemoryCache> _contentIdCaches = new ConcurrentDictionary<NamespaceId, MemoryCache>();
		private readonly IOptionsMonitor<MemoryCacheContentIdSettings> _options;

		public MemoryCachedContentIdStore(IContentIdStore actualContentIdStore, IOptionsMonitor<MemoryCacheContentIdSettings> options, DataStoreRequestPolicy? requestPolicy = null)
		{
			_requestPolicy = requestPolicy;
			_actualContentIdStore = actualContentIdStore;
			_options = options;
		}

		public IContentIdStore GetUnderlyingContentIdStore()
		{
			return _actualContentIdStore;
		}

		public void Clear()
		{
			lock (_cacheLock)
			{
				_cacheVersion++;
				foreach (MemoryCache cache in _contentIdCaches.Values)
				{
					cache.Clear();
				}
			}
		}

		public async IAsyncEnumerable<ContentIdMapping> GetContentIdMappingsAsync(NamespaceId ns, ContentId identifier, [EnumeratorCancellation] CancellationToken cancellationToken)
		{
			if (_requestPolicy?.UseDataStore == true)
			{
				await foreach (ContentIdMapping mapping in _actualContentIdStore.GetContentIdMappingsAsync(ns, identifier, cancellationToken))
				{
					yield return mapping;
				}
				yield break;
			}

			MemoryCache cache = GetCacheForNamespace(ns);
			ContentIdMapping[]? mappings;
			long version;
			lock (_cacheLock)
			{
				version = _cacheVersion;
				cache.TryGetValue(identifier, out mappings);
			}
			if (mappings == null)
			{
				mappings = await _actualContentIdStore.GetContentIdMappingsAsync(ns, identifier, cancellationToken).Select(CloneMapping).ToArrayAsync(cancellationToken);
				// Do not retain misses or publish a read that raced with a successful write.
				lock (_cacheLock)
				{
					if (mappings.Length != 0 && version == _cacheVersion)
					{
						using ICacheEntry entry = cache.CreateEntry(identifier);
						entry.Value = mappings;
						entry.Size = mappings.Sum(mapping => 4 + mapping.ReferencedBlobs.Length * 20);
						if (_options.CurrentValue.EnableSlidingExpiry)
						{
							entry.SlidingExpiration = TimeSpan.FromMinutes(_options.CurrentValue.SlidingExpirationMinutes);
						}
					}
				}
			}
			foreach (ContentIdMapping mapping in mappings)
			{
				cancellationToken.ThrowIfCancellationRequested();
				yield return CloneMapping(mapping);
			}
		}

		public async Task PutAsync(NamespaceId ns, ContentId contentId, BlobId[] blobIdentifiers, ulong compressedSize, ulong rawSize, CancellationToken cancellationToken)
		{
			if (_requestPolicy?.UseDataStore == true)
			{
				await _actualContentIdStore.PutAsync(ns, contentId, blobIdentifiers, compressedSize, rawSize, cancellationToken);
				return;
			}

			await _actualContentIdStore.PutAsync(ns, contentId, blobIdentifiers, compressedSize, rawSize, cancellationToken);
			lock (_cacheLock)
			{
				_cacheVersion++;
				GetCacheForNamespace(ns).Remove(contentId);
			}
		}

		private static ContentIdMapping CloneMapping(ContentIdMapping mapping)
		{
			// Neither the underlying store nor callers may mutate cached candidate metadata.
			return new ContentIdMapping(mapping.Weight, mapping.ReferencedBlobs.Select(blob => new BlobId(blob.HashData.ToArray())).ToArray())
			{
				OnResolved = mapping.OnResolved
			};
		}

		private MemoryCache GetCacheForNamespace(NamespaceId ns)
		{
			return _contentIdCaches.GetOrAdd(ns, id => new MemoryCache(_options.CurrentValue));
		}
	}
}
