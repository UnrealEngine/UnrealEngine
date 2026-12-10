// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	private readonly Lazy<IBlobService>? _blobService;
	private readonly IOptionsMonitor<GalileoSettings> _settings;
	private readonly ILogger<GalileoContentIdStore> _logger;
	private readonly GalileoRepairTelemetry _telemetry;
	private readonly Func<string, Func<Task>, Task> _runBackgroundTask;
	private readonly IContentIdStore _scyllaContentIdStore;
	private readonly IContentIdStore _datastoreContentIdStore;

	public GalileoContentIdStore(IServiceProvider provider, IOptionsMonitor<GalileoSettings> settings, ILogger<GalileoContentIdStore> logger)
		: this(CreateScyllaStore(provider), ActivatorUtilities.CreateInstance<DataStoreContentIdStore>(provider), settings, logger, provider.GetRequiredService<GalileoRepairTelemetry>(), requestPolicy: provider.GetRequiredService<DataStoreRequestPolicy>(), blobService: new Lazy<IBlobService>(provider.GetRequiredService<IBlobService>))
	{
	}

	internal GalileoContentIdStore(IContentIdStore scyllaContentIdStore, IContentIdStore datastoreContentIdStore, IOptionsMonitor<GalileoSettings> settings, ILogger<GalileoContentIdStore> logger, GalileoRepairTelemetry telemetry, Func<string, Func<Task>, Task>? runBackgroundTask = null, DataStoreRequestPolicy? requestPolicy = null, Lazy<IBlobService>? blobService = null)
	{
		_requestPolicy = requestPolicy;
		_blobService = blobService;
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
		if (settings.WriteOnly && !settings.ReadFromDataStore)
		{
			await foreach (ContentIdMapping mapping in _scyllaContentIdStore.GetContentIdMappingsAsync(ns, identifier, cancellationToken))
			{
				yield return mapping;
			}
			yield break;
		}

		using CancellationTokenSource pending = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
		Task<(ContentIdMapping[] Value, bool Succeeded)> comparison = ReadComparisonAsync();
		ContentIdMapping[] mappings;
		try
		{
			mappings = settings.ReadFromDataStore
				? await _datastoreContentIdStore.GetContentIdMappingsAsync(ns, identifier, pending.Token).ToArrayAsync(pending.Token)
				: await _scyllaContentIdStore.GetContentIdMappingsAsync(ns, identifier, pending.Token).ToArrayAsync(pending.Token);
		}
		catch
		{
			await pending.CancelAsync();
			await comparison;
			throw;
		}
		(ContentIdMapping[] comparisonMappings, bool compared) = await comparison;
		ContentIdMapping[] scyllaMappings = settings.ReadFromDataStore ? comparisonMappings : mappings;
		ContentIdMapping[] datastoreMappings = settings.ReadFromDataStore ? mappings : comparisonMappings;
		cancellationToken.ThrowIfCancellationRequested();
		if (compared && scyllaMappings.Any(mapping => mapping.ReferencedBlobs.Length != 0))
		{
			// Datastore currently retains one representation; legacy records may have no weight.
			bool hasCommonRepresentation = scyllaMappings.Any(primary => datastoreMappings.Any(other => primary.ReferencedBlobs.Length != 0 && primary.ReferencedBlobs.SequenceEqual(other.ReferencedBlobs)));
			if (!hasCommonRepresentation)
			{
				_telemetry.RecordMismatch("cid", ns);
				if (settings.Repair && !settings.ReadFromDataStore)
				{
					// Copy candidates so cached Scylla metadata never captures a request's repair notification.
					scyllaMappings = scyllaMappings.Select(mapping => new ContentIdMapping(mapping.Weight, mapping.ReferencedBlobs)
					{
						OnResolved = () => RepairMapping(ns, identifier, mapping)
					}).ToArray();
				}
			}
			if (settings.ReadFromDataStore && (settings.Repair || hasCommonRepresentation))
			{
				ValidateMappingsInBackground(ns, identifier, scyllaMappings, datastoreMappings, hasCommonRepresentation, settings.Repair);
			}
		}
		else if (compared && settings.ReadFromDataStore && datastoreMappings.Length != 0 && !scyllaMappings.Any(mapping => mapping.ReferencedBlobs.Length != 0))
		{
			_telemetry.RecordMismatch("cid", ns);
		}

		IEnumerable<ContentIdMapping> results = settings.ReadFromDataStore
			? datastoreMappings
			: scyllaMappings.Concat(datastoreMappings);
		foreach (ContentIdMapping mapping in results)
		{
			cancellationToken.ThrowIfCancellationRequested();
			yield return mapping;
		}

		async Task<(ContentIdMapping[] Value, bool Succeeded)> ReadComparisonAsync()
		{
			try
			{
				ContentIdMapping[] value = settings.ReadFromDataStore
					? await _scyllaContentIdStore.GetContentIdMappingsAsync(ns, identifier, pending.Token).ToArrayAsync(pending.Token)
					: await _datastoreContentIdStore.GetContentIdMappingsAsync(ns, identifier, pending.Token).ToArrayAsync(pending.Token);
				return (value, true);
			}
			catch (OperationCanceledException) when (pending.IsCancellationRequested)
			{
				return (Array.Empty<ContentIdMapping>(), false);
			}
			catch (Exception exception)
			{
				_logger.LogError(exception, "Unable to read {Store} for Galileo comparison, skipping comparison and repair.", settings.ReadFromDataStore ? "Scylla" : "DataStore");
				return (Array.Empty<ContentIdMapping>(), false);
			}
		}
	}

	private void RepairMapping(NamespaceId ns, ContentId identifier, ContentIdMapping mapping)
	{
		// Snapshot before scheduling because the selected blobs are also returned to the caller.
		ContentId repairIdentifier = new(identifier.HashData.ToArray());
		BlobId[] repairBlobs = mapping.ReferencedBlobs.Select(blob => new BlobId(blob.HashData.ToArray())).ToArray();
		ulong compressedSize = (ulong)mapping.Weight;
		_ = _runBackgroundTask("galileo.repair.cid", () => WriteRepairMappingAsync(ns, repairIdentifier, repairBlobs, compressedSize));
	}

	private async Task WriteRepairMappingAsync(NamespaceId ns, ContentId identifier, BlobId[] blobs, ulong compressedSize)
	{
		try
		{
			ulong rawSize = 0; // Scylla does not store raw size.
			_telemetry.RecordAttempt("cid", ns);
			await _datastoreContentIdStore.PutAsync(ns, identifier, blobs, compressedSize, rawSize, CancellationToken.None);
			_telemetry.RecordCompleted("cid", ns, success: true);
		}
		catch (Exception e)
		{
			_telemetry.RecordCompleted("cid", ns, success: false);
			_logger.LogError(e, "Unhandled exception while repairing content id {ContentId} in {Namespace}, this content id will be ignored.", identifier, ns);
		}
	}

	private void ValidateMappingsInBackground(NamespaceId ns, ContentId identifier, ContentIdMapping[] mappings, ContentIdMapping[] datastoreMappings, bool hasCommonRepresentation, bool repair)
	{
		ContentId repairIdentifier = new(identifier.HashData.ToArray());
		// DataStore can retain only a single-blob representation.
		ContentIdMapping[] candidates = mappings.Where(mapping => mapping.ReferencedBlobs.Length == 1).Select(mapping => new ContentIdMapping(mapping.Weight,
			mapping.ReferencedBlobs.Select(blob => new BlobId(blob.HashData.ToArray())).ToArray())).ToArray();
		ContentIdMapping[] retained = datastoreMappings.Select(mapping => new ContentIdMapping(mapping.Weight,
			mapping.ReferencedBlobs.Select(blob => new BlobId(blob.HashData.ToArray())).ToArray())).ToArray();
		_ = _runBackgroundTask("galileo.repair.cid", async () =>
		{
			try
			{
				IBlobService blobs = _blobService?.Value ?? throw new InvalidOperationException("Content-ID repair requires a blob service.");
				// Validate against storage itself: the DataStore blob index may also need repair.
				if (hasCommonRepresentation)
				{
					ContentIdMapping? available = await ContentIdResolver.SelectMappingAsync(retained,
						(blob, token) => blobs.ExistsInRootStoreAsync(ns, blob, token), CancellationToken.None);
					if (available != null)
					{
						return;
					}
					_telemetry.RecordMismatch("cid", ns);
				}
				if (!repair)
				{
					return;
				}
				ContentIdMapping? selected = await ContentIdResolver.SelectMappingAsync(candidates,
					(blob, token) => blobs.ExistsInRootStoreAsync(ns, blob, token), CancellationToken.None);
				if (selected != null)
				{
					await WriteRepairMappingAsync(ns, repairIdentifier, selected.ReferencedBlobs, (ulong)selected.Weight);
				}
			}
			catch (Exception e)
			{
				_logger.LogError(e, "Unable to validate Scylla content id {ContentId} in {Namespace} for datastore repair.", repairIdentifier, ns);
			}
		});
	}
}
