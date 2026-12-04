// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Linq;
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
	private readonly DataStoreRequestPolicy? _requestPolicy;
	private readonly IOptionsMonitor<GalileoSettings> _settings;
	private readonly ILogger<GalileoContentIdStore> _logger;
	private readonly GalileoRepairTelemetry _telemetry;
	private readonly Func<string, Func<Task>, Task> _runBackgroundTask;
	private readonly IContentIdStore _scyllaContentIdStore;
	private readonly IContentIdStore _datastoreContentIdStore;

	public GalileoContentIdStore(IServiceProvider provider, IOptionsMonitor<GalileoSettings> settings, ILogger<GalileoContentIdStore> logger)
		: this(CreateScyllaStore(provider), ActivatorUtilities.CreateInstance<DataStoreContentIdStore>(provider), settings, logger, provider.GetRequiredService<GalileoRepairTelemetry>(), requestPolicy: provider.GetRequiredService<DataStoreRequestPolicy>())
	{
	}

	internal GalileoContentIdStore(IContentIdStore scyllaContentIdStore, IContentIdStore datastoreContentIdStore, IOptionsMonitor<GalileoSettings> settings, ILogger<GalileoContentIdStore> logger, GalileoRepairTelemetry telemetry, Func<string, Func<Task>, Task>? runBackgroundTask = null, DataStoreRequestPolicy? requestPolicy = null)
	{
		_requestPolicy = requestPolicy;
		_settings = settings;
		_logger = logger;
		_telemetry = telemetry;
		_runBackgroundTask = runBackgroundTask ?? BackgroundTask.Run;
		_scyllaContentIdStore = scyllaContentIdStore;
		_datastoreContentIdStore = datastoreContentIdStore;
	}

	private static IContentIdStore CreateScyllaStore(IServiceProvider provider)
	{
		IContentIdStore store = ActivatorUtilities.CreateInstance<ScyllaContentIdStore>(provider);
		MemoryCacheContentIdSettings settings = provider.GetRequiredService<IOptionsMonitor<MemoryCacheContentIdSettings>>().CurrentValue;
		return settings.Enabled ? ActivatorUtilities.CreateInstance<MemoryCachedContentIdStore>(provider, store) : store;
	}

	public async Task PutAsync(NamespaceId ns, ContentId contentId, BlobId[] blobIdentifiers, ulong compressedSize, ulong rawSize, CancellationToken cancellationToken = default)
	{
		if (_requestPolicy?.UseDataStore == true)
		{
			await _datastoreContentIdStore.PutAsync(ns, contentId, blobIdentifiers, compressedSize, rawSize, cancellationToken);
			return;
		}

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
		if (_requestPolicy?.UseDataStore == true)
		{
			await foreach (ContentIdMapping mapping in _datastoreContentIdStore.GetContentIdMappingsAsync(ns, identifier, cancellationToken))
			{
				yield return mapping;
			}
			yield break;
		}

		GalileoSettings settings = _settings.CurrentValue;
		using CancellationTokenSource pending = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
		Task<ContentIdMapping[]?> secondary = settings.WriteOnly
			? Task.FromResult<ContentIdMapping[]?>(null)
			: ReadDataStoreMappingsAsync(ns, identifier, pending.Token);
		ContentIdMapping[] scyllaMappings;
		try
		{
			scyllaMappings = await _scyllaContentIdStore.GetContentIdMappingsAsync(ns, identifier, pending.Token).ToArrayAsync(pending.Token);
		}
		catch
		{
			await pending.CancelAsync();
			try
			{
				await secondary;
			}
			catch (OperationCanceledException) when (pending.IsCancellationRequested)
			{
				// Observe the canceled shadow read before propagating the primary failure.
			}
			throw;
		}
		ContentIdMapping[]? datastoreMappings = await secondary;
		cancellationToken.ThrowIfCancellationRequested();
		if (datastoreMappings != null && scyllaMappings.Any(mapping => mapping.ReferencedBlobs.Length != 0))
		{
			// Datastore currently retains one representation; legacy records may have no weight.
			bool hasCommonRepresentation = scyllaMappings.Any(primary => datastoreMappings.Any(other => primary.ReferencedBlobs.Length != 0 && primary.ReferencedBlobs.SequenceEqual(other.ReferencedBlobs)));
			if (!hasCommonRepresentation)
			{
				_telemetry.RecordMismatch("cid", ns);
				if (settings.Repair)
				{
					// Copy candidates so cached Scylla metadata never captures a request's repair notification.
					scyllaMappings = scyllaMappings.Select(mapping => new ContentIdMapping(mapping.Weight, mapping.ReferencedBlobs)
					{
						OnResolved = () => RepairMapping(ns, identifier, mapping)
					}).ToArray();
				}
			}
		}
		foreach (ContentIdMapping mapping in scyllaMappings.Concat(datastoreMappings ?? Array.Empty<ContentIdMapping>()))
		{
			cancellationToken.ThrowIfCancellationRequested();
			yield return mapping;
		}
	}

	private void RepairMapping(NamespaceId ns, ContentId identifier, ContentIdMapping mapping)
	{
		// Snapshot before scheduling because the selected blobs are also returned to the caller.
		ContentId repairIdentifier = new(identifier.HashData.ToArray());
		BlobId[] repairBlobs = mapping.ReferencedBlobs.Select(blob => new BlobId(blob.HashData.ToArray())).ToArray();
		ulong compressedSize = (ulong)mapping.Weight;
		_ = _runBackgroundTask("galileo.repair.cid", async () =>
		{
			try
			{
				ulong rawSize = 0; // Scylla does not store raw size.
				_telemetry.RecordAttempt("cid", ns);
				await _datastoreContentIdStore.PutAsync(ns, repairIdentifier, repairBlobs, compressedSize, rawSize, CancellationToken.None);
				_telemetry.RecordCompleted("cid", ns, success: true);
			}
			catch (Exception e)
			{
				_telemetry.RecordCompleted("cid", ns, success: false);
				_logger.LogError(e, "Unhandled exception while repairing content id {ContentId} in {Namespace}, this content id will be ignored.", repairIdentifier, ns);
			}
		});
	}

	private async Task<ContentIdMapping[]?> ReadDataStoreMappingsAsync(NamespaceId ns, ContentId identifier, CancellationToken cancellationToken)
	{
		try
		{
			return await _datastoreContentIdStore.GetContentIdMappingsAsync(ns, identifier, cancellationToken).ToArrayAsync(cancellationToken);
		}
		catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
		{
			throw;
		}
		catch (Exception e)
		{
			_logger.LogError(e, "Unhandled exception from datastore content id store, this will be ignored.");
			return null;
		}
	}
}
