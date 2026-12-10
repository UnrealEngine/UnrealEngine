// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common;

namespace Jupiter.Implementation
{
	public class MemoryContentIdStore : IContentIdStore
	{
		private readonly ConcurrentDictionary<NamespaceId, ConcurrentDictionary<ContentId, SortedList<int, BlobId[]>>> _contentIds = new ConcurrentDictionary<NamespaceId, ConcurrentDictionary<ContentId, SortedList<int, BlobId[]>>>();

		public Task PutAsync(NamespaceId ns, ContentId contentId, BlobId[] blobIdentifiers, ulong compressedSize, ulong rawSize, CancellationToken cancellationToken)
		{
			int contentWeight = (int)compressedSize;
			_contentIds.AddOrUpdate(ns, (_) =>
			{
				ConcurrentDictionary<ContentId, SortedList<int, BlobId[]>> dict = new()
				{
					[contentId] = new SortedList<int, BlobId[]>
					{
						{contentWeight, blobIdentifiers }
					}
				};

				return dict;
			}, (_, dict) =>
			{
				dict.AddOrUpdate(contentId, (_) =>
				{
					return new SortedList<int, BlobId[]>
					{
						{ contentWeight, blobIdentifiers }
					};
				}, (_, mappings) =>
				{
					mappings[contentWeight] = blobIdentifiers;
					return mappings;
				});

				return dict;
			});

			return Task.CompletedTask;
		}

		public async IAsyncEnumerable<ContentIdMapping> GetContentIdMappingsAsync(NamespaceId ns, ContentId identifier, [EnumeratorCancellation] CancellationToken cancellationToken)
		{
			await Task.CompletedTask;

			if (_contentIds.TryGetValue(ns, out ConcurrentDictionary<ContentId, SortedList<int, BlobId[]>>? contentIdsForNamespace))
			{
				if (contentIdsForNamespace.TryGetValue(identifier, out SortedList<int, BlobId[]>? contentIdMappings))
				{
					// copy the mappings so that it can be updated while this enumerator is running
					SortedList<int, BlobId[]> mappings = new SortedList<int, BlobId[]>(contentIdMappings);
					foreach ((int weight, BlobId[] blobs) in mappings)
					{
						yield return new ContentIdMapping(weight, blobs);
					}
				}
			}
		}
	}
}
