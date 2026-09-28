// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;

namespace Jupiter.Implementation;

/// <summary>
/// Temporary storage layer for coordinating content id data between scylla and data store
/// </summary>
public class GalileoContentIdStore : IContentIdStore
{
	private readonly IOptionsMonitor<GalileoSettings> _settings;
	private readonly ILogger<GalileoContentIdStore> _logger;
	private readonly IContentIdStore _scyllaContentIdStore;
	private readonly IContentIdStore _datastoreContentIdStore;

	public GalileoContentIdStore(IServiceProvider provider, IOptionsMonitor<GalileoSettings> settings, ILogger<GalileoContentIdStore> logger)
		: this(ActivatorUtilities.CreateInstance<ScyllaContentIdStore>(provider), ActivatorUtilities.CreateInstance<DataStoreContentIdStore>(provider), settings, logger)
	{
	}

	internal GalileoContentIdStore(IContentIdStore scyllaContentIdStore, IContentIdStore datastoreContentIdStore, IOptionsMonitor<GalileoSettings> settings, ILogger<GalileoContentIdStore> logger)
	{
		_settings = settings;
		_logger = logger;
		_scyllaContentIdStore = scyllaContentIdStore;
		_datastoreContentIdStore = datastoreContentIdStore;
	}

	public async Task<BlobId[]?> ResolveAsync(NamespaceId ns, ContentId contentId, bool mustBeContentId = false, CancellationToken cancellationToken = default)
	{
		Task<BlobId[]?> dataStoreBlobsTask = Task.FromResult<BlobId[]?>(null);
		if (!_settings.CurrentValue.WriteOnly)
		{
			dataStoreBlobsTask = _datastoreContentIdStore.ResolveAsync(ns, contentId, mustBeContentId, cancellationToken);
		}

		BlobId[]? scyllaBlobs  = await _scyllaContentIdStore.ResolveAsync(ns, contentId, mustBeContentId, cancellationToken);

		if (!_settings.CurrentValue.WriteOnly)
		{
			try
			{
				BlobId[] dataStoreBlobs = await dataStoreBlobsTask ?? Array.Empty<BlobId>();
				bool hadScyllaBlobs = (scyllaBlobs?.Length ?? 0) != 0;
				
				if (scyllaBlobs != null && !scyllaBlobs.SequenceEqual(dataStoreBlobs))
				{
					_logger.LogWarning("Mismatching state for Content Id {ContentId} in {Namespace}. Scylla: {ScyllaState} DataStore: {DataStoreState}", contentId, ns, scyllaBlobs, dataStoreBlobs);

					if (_settings.CurrentValue.Repair && hadScyllaBlobs)
					{
						// Fetch mappings and write repairs independently of the request's lifetime.
						_ = BackgroundTask.Run("galileo.repair.cid", async () =>
						{
							try
							{
								await foreach (ContentIdMapping mapping in _scyllaContentIdStore.GetContentIdMappingsAsync(ns, contentId, CancellationToken.None))
								{
									ulong rawSize = 0; // we are unable to determine rawsize as the Scylla tables do not store it
									await _datastoreContentIdStore.PutAsync(ns, contentId, mapping.ReferencedBlobs, (ulong)mapping.Weight, rawSize, CancellationToken.None);
								}

								_logger.LogInformation("Repaired {ContentId} in {Namespace}", contentId, ns);
							}
							catch (Exception e)
							{
								_logger.LogError(e, "Unhandled exception while repairing content id {ContentId} in {Namespace}, this content id will be ignored.", contentId, ns);
							}
						});
					}
				}
			}
			catch (Exception e)
			{
				_logger.LogError(e, "Unhandled exception from datastore content id store, this will be ignored.");
			}
		}

		return scyllaBlobs;
	}

	public async Task PutAsync(NamespaceId ns, ContentId contentId, BlobId[] blobIdentifiers, ulong compressedSize, ulong rawSize, CancellationToken cancellationToken = default)
	{
		Task datastorePut = _datastoreContentIdStore.PutAsync(ns, contentId, blobIdentifiers, compressedSize, rawSize, cancellationToken);

		await _scyllaContentIdStore.PutAsync(ns, contentId, blobIdentifiers, compressedSize, rawSize, cancellationToken);

		try
		{
			await datastorePut;
		}
		catch (Exception e)
		{
			_logger.LogError(e, "Unhandled exception from datastore content id store, this will be ignored.");
		}
	}

	public async IAsyncEnumerable<ContentIdMapping> GetContentIdMappingsAsync(NamespaceId ns, ContentId identifier, [EnumeratorCancellation] CancellationToken cancellationToken = default)
	{
		await foreach (ContentIdMapping mapping in _scyllaContentIdStore.GetContentIdMappingsAsync(ns, identifier, cancellationToken))
		{
			yield return mapping;
		}

		IAsyncEnumerable<ContentIdMapping>? dataStoreMappings = null;
		try
		{
			dataStoreMappings = _datastoreContentIdStore.GetContentIdMappingsAsync(ns, identifier, cancellationToken);
		}
		catch (Exception e)
		{
			_logger.LogError(e, "Unhandled exception from datastore content id store, this will be ignored.");
		}

		if (dataStoreMappings != null)
		{
			await foreach (ContentIdMapping mapping in dataStoreMappings)
			{
				yield return mapping;
			}
		}
	}
}