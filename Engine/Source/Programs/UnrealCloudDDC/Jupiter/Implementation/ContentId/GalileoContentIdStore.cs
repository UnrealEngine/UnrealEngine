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
	private readonly ScyllaContentIdStore _scyllaContentIdStore;
	private readonly DataStoreContentIdStore _datastoreContentIdStore;

	public GalileoContentIdStore(IServiceProvider provider, IOptionsMonitor<GalileoSettings> settings, ILogger<GalileoContentIdStore> logger)
	{
		_settings = settings;
		_logger = logger;
		_scyllaContentIdStore = ActivatorUtilities.CreateInstance<ScyllaContentIdStore>(provider);
		_datastoreContentIdStore = ActivatorUtilities.CreateInstance<DataStoreContentIdStore>(provider);
	}

	public async Task<BlobId[]?> ResolveAsync(NamespaceId ns, ContentId contentId, bool mustBeContentId = false, CancellationToken cancellationToken = default)
	{
		Task datastoreResolve = _settings.CurrentValue.WriteOnly ? Task.CompletedTask : _datastoreContentIdStore.ResolveAsync(ns, contentId, mustBeContentId, cancellationToken);

		BlobId[]? result = await _scyllaContentIdStore.ResolveAsync(ns, contentId, mustBeContentId, cancellationToken);

		try
		{
			await datastoreResolve;
		}
		catch (InvalidContentIdException)
		{
			// ignore missing content ids
		}
		catch (Exception e)
		{
			_logger.LogError(e, "Unhandled exception from datastore content id store, this will be ignored.");
		}

		return result;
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