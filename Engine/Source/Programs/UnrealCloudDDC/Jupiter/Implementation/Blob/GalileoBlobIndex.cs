// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;

namespace Jupiter.Implementation.Blob;

/// <summary>
/// Temporary storage layer for coordinating blob index data between scylla and data store
/// </summary>
public class GalileoBlobIndex : IBlobIndex
{
	private readonly DataStoreRequestPolicy? _requestPolicy;
	private readonly IOptionsMonitor<GalileoSettings> _settings;
	private readonly ILogger<GalileoBlobIndex> _logger;
	private readonly GalileoRepairTelemetry _telemetry;
	private readonly Func<string, Func<Task>, Task> _runBackgroundTask;
	private readonly IBlobIndex _scyllaBlobIndex;
	private readonly IBlobIndex _datastoreBlobIndex;

	internal IBlobIndex ScyllaStore => _scyllaBlobIndex;

	public GalileoBlobIndex(IServiceProvider provider, IOptionsMonitor<GalileoSettings> settings, ILogger<GalileoBlobIndex> logger)
		: this(ActivatorUtilities.CreateInstance<ScyllaBlobIndex>(provider), ActivatorUtilities.CreateInstance<DataStoreBlobIndex>(provider), settings, logger, provider.GetRequiredService<GalileoRepairTelemetry>(), requestPolicy: provider.GetRequiredService<DataStoreRequestPolicy>())
	{
	}

	internal GalileoBlobIndex(IBlobIndex scyllaBlobIndex, IBlobIndex datastoreBlobIndex, IOptionsMonitor<GalileoSettings> settings, ILogger<GalileoBlobIndex> logger, GalileoRepairTelemetry telemetry, Func<string, Func<Task>, Task>? runBackgroundTask = null, DataStoreRequestPolicy? requestPolicy = null)
	{
		_requestPolicy = requestPolicy;
		_settings = settings;
		_logger = logger;
		_telemetry = telemetry;
		_runBackgroundTask = runBackgroundTask ?? BackgroundTask.Run;
		_scyllaBlobIndex = scyllaBlobIndex;
		_datastoreBlobIndex = datastoreBlobIndex;
	}

	public async Task AddBlobToIndexAsync(NamespaceId ns, BlobId id, ulong rawSize, string? region = null, CancellationToken cancellationToken = default)
	{
		if (_requestPolicy?.UseDataStore == true)
		{
			await _datastoreBlobIndex.AddBlobToIndexAsync(ns, id, rawSize, region, cancellationToken);
			return;
		}

		Task datastoreAdd = _datastoreBlobIndex.AddBlobToIndexAsync(ns, id, rawSize, region, cancellationToken);
		await _scyllaBlobIndex.AddBlobToIndexAsync(ns, id, rawSize, region, cancellationToken);
		try
		{
			await datastoreAdd;
		}
		catch (OperationCanceledException)
		{
			// Cancellation is expected and can be ignored for the datastore operation.
		}
		catch (Exception e)
		{
			_logger.LogError(e, "Unhandled exception from datastore blob index, this will be ignored.");
		}
	}

	public async Task RemoveBlobFromRegionAsync(NamespaceId ns, BlobId id, string? region = null, CancellationToken cancellationToken = default)
	{
		Task datastoreRemove = _datastoreBlobIndex.RemoveBlobFromRegionAsync(ns, id, region, cancellationToken);
		await _scyllaBlobIndex.RemoveBlobFromRegionAsync(ns, id, region, cancellationToken);
		try
		{
			await datastoreRemove;
		}
		catch (OperationCanceledException)
		{
			// Cancellation is expected and can be ignored for the datastore operation.
		}
		catch (Exception e)
		{
			_logger.LogError(e, "Unhandled exception from datastore blob index, this will be ignored.");
		}
	}

	public async Task RemoveBlobFromAllRegionsAsync(NamespaceId ns, BlobId id, CancellationToken cancellationToken = default)
	{
		if (_requestPolicy?.UseDataStore == true)
		{
			await _datastoreBlobIndex.RemoveBlobFromAllRegionsAsync(ns, id, cancellationToken);
			return;
		}

		Task datastoreRemove = _datastoreBlobIndex.RemoveBlobFromAllRegionsAsync(ns, id, cancellationToken);
		await _scyllaBlobIndex.RemoveBlobFromAllRegionsAsync(ns, id, cancellationToken);
		try
		{
			await datastoreRemove;
		}
		catch (OperationCanceledException)
		{
			// Cancellation is expected and can be ignored for the datastore operation.
		}
		catch (Exception e)
		{
			_logger.LogError(e, "Unhandled exception from datastore blob index, this will be ignored.");
		}
	}

	public async Task<bool> BlobExistsInRegionAsync(NamespaceId ns, BlobId blobIdentifier, string? region = null, CancellationToken cancellationToken = default)
	{
		if (_requestPolicy?.UseDataStore == true)
		{
			return await _datastoreBlobIndex.BlobExistsInRegionAsync(ns, blobIdentifier, region, cancellationToken);
		}

		GalileoSettings settings = _settings.CurrentValue;
		if (settings.WriteOnly && !settings.ReadFromDataStore)
		{
			return await _scyllaBlobIndex.BlobExistsInRegionAsync(ns, blobIdentifier, region, cancellationToken);
		}

		using CancellationTokenSource pending = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
		Task<(bool Value, bool Succeeded)> comparison = ReadComparisonAsync();
		bool exists;
		try
		{
			exists = settings.ReadFromDataStore
				? await _datastoreBlobIndex.BlobExistsInRegionAsync(ns, blobIdentifier, region, pending.Token)
				: await _scyllaBlobIndex.BlobExistsInRegionAsync(ns, blobIdentifier, region, pending.Token);
		}
		catch
		{
			await pending.CancelAsync();
			await comparison;
			throw;
		}
		(bool comparisonExists, bool compared) = await comparison;
		if (settings.ReadFromDataStore)
		{
			cancellationToken.ThrowIfCancellationRequested();
		}
		bool scyllaExists = settings.ReadFromDataStore ? comparisonExists : exists;
		bool datastoreExists = settings.ReadFromDataStore ? exists : comparisonExists;
		if (compared && scyllaExists != datastoreExists)
		{
			_telemetry.RecordMismatch("blob", ns);
			if (settings.Repair && scyllaExists)
			{
				RepairInBackground(ns, blobIdentifier, region);
			}
		}
		return exists;

		async Task<(bool Value, bool Succeeded)> ReadComparisonAsync()
		{
			try
			{
				bool value = settings.ReadFromDataStore
					? await _scyllaBlobIndex.BlobExistsInRegionAsync(ns, blobIdentifier, region, pending.Token)
					: await _datastoreBlobIndex.BlobExistsInRegionAsync(ns, blobIdentifier, region, pending.Token);
				return (value, true);
			}
			catch (OperationCanceledException) when (pending.IsCancellationRequested)
			{
				return (false, false);
			}
			catch (Exception exception)
			{
				_logger.LogError(exception, "Unable to read {Store} for Galileo comparison, skipping comparison and repair.", settings.ReadFromDataStore ? "Scylla" : "DataStore");
				return (false, false);
			}
		}
	}

	private void RepairInBackground(NamespaceId ns, BlobId blobIdentifier, string? region)
	{
		_ = _runBackgroundTask("galileo.repair.blob", async () =>
		{
			try
			{
				ulong rawSize = 0; // Scylla does not store raw size.
				_telemetry.RecordAttempt("blob", ns);
				await _datastoreBlobIndex.AddBlobToIndexAsync(ns, blobIdentifier, rawSize, region, CancellationToken.None);
				_telemetry.RecordCompleted("blob", ns, success: true);
			}
			catch (Exception e)
			{
				_telemetry.RecordCompleted("blob", ns, success: false);
				_logger.LogError(e, "Unhandled exception from datastore blob index while repairing {Blob} in {Namespace}, this blob will be ignored.", blobIdentifier, ns);
			}
		});
	}

	public async Task<List<string>> GetBlobRegionsAsync(NamespaceId ns, BlobId blob, CancellationToken cancellationToken = default)
	{
		if (_requestPolicy?.UseDataStore == true)
		{
			return await _datastoreBlobIndex.GetBlobRegionsAsync(ns, blob, cancellationToken);
		}

		GalileoSettings settings = _settings.CurrentValue;
		if (settings.WriteOnly && !settings.ReadFromDataStore)
		{
			return await _scyllaBlobIndex.GetBlobRegionsAsync(ns, blob, cancellationToken);
		}

		using CancellationTokenSource pending = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
		Task comparison = ReadComparisonAsync();
		List<string> regions;
		try
		{
			regions = settings.ReadFromDataStore
				? await _datastoreBlobIndex.GetBlobRegionsAsync(ns, blob, pending.Token)
				: await _scyllaBlobIndex.GetBlobRegionsAsync(ns, blob, pending.Token);
		}
		catch
		{
			await pending.CancelAsync();
			await comparison;
			throw;
		}
		await comparison;
		if (settings.ReadFromDataStore)
		{
			cancellationToken.ThrowIfCancellationRequested();
		}
		return regions;

		async Task ReadComparisonAsync()
		{
			try
			{
				// DataStore reports local presence only, so remote Scylla regions are not comparable.
				if (settings.ReadFromDataStore)
				{
					await _scyllaBlobIndex.GetBlobRegionsAsync(ns, blob, pending.Token);
				}
				else
				{
					await _datastoreBlobIndex.GetBlobRegionsAsync(ns, blob, pending.Token);
				}
			}
			catch (OperationCanceledException) when (pending.IsCancellationRequested)
			{
				// The comparison must be observed before completing the selected read.
			}
			catch (Exception exception)
			{
				_logger.LogError(exception, "Unable to read {Store} for Galileo comparison, skipping comparison and repair.", settings.ReadFromDataStore ? "Scylla" : "DataStore");
			}
		}
	}

	public IAsyncEnumerable<(NamespaceId, BlobId)> GetAllBlobsAsync(CancellationToken cancellationToken = default)
	{
		return _scyllaBlobIndex.GetAllBlobsAsync(cancellationToken);
	}

	public IAsyncEnumerable<(NamespaceId, BaseBlobReference)> GetAllBlobReferencesAsync(CancellationToken cancellationToken = default)
	{
		return _scyllaBlobIndex.GetAllBlobReferencesAsync(cancellationToken);
	}

	public IAsyncEnumerable<BaseBlobReference> GetBlobReferencesAsync(NamespaceId ns, BlobId id, CancellationToken cancellationToken = default)
	{
		return _scyllaBlobIndex.GetBlobReferencesAsync(ns, id, cancellationToken);
	}

	public Task AddRefToBlobsAsync(NamespaceId ns, BucketId bucket, RefId key, BlobId[] blobs, CancellationToken cancellationToken = default)
	{
		return _scyllaBlobIndex.AddRefToBlobsAsync(ns, bucket, key, blobs, cancellationToken);
	}

	public Task RemoveReferencesAsync(NamespaceId ns, BlobId id, List<BaseBlobReference>? referencesToRemove, CancellationToken cancellationToken = default)
	{
		return _scyllaBlobIndex.RemoveReferencesAsync(ns, id, referencesToRemove, cancellationToken);
	}

	public Task AddBlobReferencesAsync(NamespaceId ns, BlobId blob, BlobId blobThatReferences, CancellationToken cancellationToken = default)
	{
		return _scyllaBlobIndex.AddBlobReferencesAsync(ns, blob, blobThatReferences, cancellationToken);
	}

	public Task AddBlobToBucketListAsync(NamespaceId ns, BucketId bucket, RefId key, BlobId blobId, long blobSize, CancellationToken cancellationToken = default)
	{
		return _scyllaBlobIndex.AddBlobToBucketListAsync(ns, bucket, key, blobId, blobSize, cancellationToken);
	}

	public Task RemoveBlobFromBucketListAsync(NamespaceId ns, BucketId bucket, RefId key, List<BlobId> blobIds, CancellationToken cancellationToken = default)
	{
		return _scyllaBlobIndex.RemoveBlobFromBucketListAsync(ns, bucket, key, blobIds, cancellationToken);
	}

	public Task<BucketStats> CalculateBucketStatisticsAsync(NamespaceId ns, BucketId bucket, CancellationToken cancellationToken = default)
	{
		return _scyllaBlobIndex.CalculateBucketStatisticsAsync(ns, bucket, cancellationToken);
	}

	public bool SupportsBlobReferenceTracking { get; } = true;
}
