// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Diagnostics.Metrics;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Extensions.Logging;

namespace Jupiter.DataStore;

/// <summary>Optional disk-staged construction of an exclusively owned replacement store.</summary>
internal interface IPartitionDiskBuildStore
{
	Task<long> BulkLoadFromDiskAsync<TObjectType>(IAsyncEnumerable<(DataStorePartitionKey Key, DataStorePartitionValue Value)> entries,
		DiskBackedRebuildSettings settings, string tempPayloadRoot, ILogger logger,
		Func<Stream, Stream>? decorate = null, CancellationToken token = default) where TObjectType : struct, IDataStoreTableObject<TObjectType>;
}

internal readonly record struct PartitionSpoolEntry(long Offset, int Length, long Ticks, bool Finalized);

/// <summary>Shared replay resolution, quotas, telemetry and cleanup; engines pack directly from spool offsets.</summary>
internal static class PartitionDiskBuild
{
	private static readonly Histogram<long> s_spoolBytes = DataStoreTelemetry.Meter.CreateHistogram<long>("jupiter.datastore.rebuild.spool_bytes", "By");
	private static readonly Histogram<long> s_survivingBytes = DataStoreTelemetry.Meter.CreateHistogram<long>("jupiter.datastore.rebuild.surviving_payload_bytes", "By");
	private static readonly Histogram<double> s_stagingDuration = DataStoreTelemetry.Meter.CreateHistogram<double>("jupiter.datastore.rebuild.staging_duration", "s");
	private static readonly Histogram<double> s_packingDuration = DataStoreTelemetry.Meter.CreateHistogram<double>("jupiter.datastore.rebuild.packing_duration", "s");

	internal static async Task<long> BuildAsync<TObjectType>(
		IAsyncEnumerable<(DataStorePartitionKey Key, DataStorePartitionValue Value)> entries,
		DiskBackedRebuildSettings settings, string tempPayloadRoot, ILogger logger,
		Func<PartitionBuildArray<KeyValuePair<DataStorePartitionKey, PartitionSpoolEntry>>, PartitionReplaySpool, CancellationToken, Task<long>> packAndPublish, CancellationToken token,
		Func<Stream, Stream>? decorate = null, int maxRecords = int.MaxValue) where TObjectType : struct, IDataStoreTableObject<TObjectType>
	{
		PartitionReplaySpool? spool = null;
		string stage = "create";
		long start = Stopwatch.GetTimestamp();
		long packingStart = 0;
		long survivingBytes = 0;
		bool succeeded = false;
		try
		{
			token.ThrowIfCancellationRequested();
			spool = new PartitionReplaySpool(settings, tempPayloadRoot, logger, decorate);
			stage = "replay";
			int headerLength = PartitionReplayBuffer.GetMergeHeaderLength<TObjectType>();
			PartitionReplayIndex resolved = new(headerLength);
			byte[] residentHeader = new byte[headerLength];
			byte[] mergedHeader = new byte[headerLength];
			await foreach ((DataStorePartitionKey key, DataStorePartitionValue value) in entries.WithCancellation(token))
			{
				token.ThrowIfCancellationRequested();
				if (value.IsDeleted())
				{
					if (resolved.Remove(key, out PartitionSpoolEntry removed))
					{
						survivingBytes -= removed.Length;
					}
					continue;
				}
				byte[] payload = value.GetFirstRow();
				long ticks = value.LastLogWriteTimeUtc.Ticks;
				bool finalized = value.IsFinalized;
				if (headerLength != 0)
				{
					bool exists = resolved.TryGetValue(key, residentHeader, out PartitionSpoolEntry current);
					PartitionReplayResolution result = PartitionReplayBuffer.Resolve<TObjectType>(residentHeader.AsSpan(0, Math.Min(current.Length, headerLength)), exists ? current.Length : 0, current.Ticks, current.Finalized,
						payload, payload.Length, ticks, finalized, mergedHeader);
					ticks = result.Ticks;
					finalized = result.Finalized;
					if (!result.UseIncoming)
					{
						if (result.HeaderChanged)
						{
							await spool.OverwriteAsync(current.Offset, mergedHeader, token);
							mergedHeader.CopyTo(residentHeader, 0);
						}
						resolved.Set(key, current with { Ticks = ticks, Finalized = finalized }, residentHeader.AsSpan(0, Math.Min(current.Length, headerLength)));
						continue;
					}
					if (result.HeaderChanged)
					{
						payload = (byte[])payload.Clone();
						mergedHeader.CopyTo(payload, 0);
					}
				}
				long offset = await spool.AppendAsync(payload, token);
				PartitionSpoolEntry previous = resolved.Set(key, new PartitionSpoolEntry(offset, payload.Length, ticks, finalized),
					payload.AsSpan(0, Math.Min(payload.Length, headerLength)));
				survivingBytes = checked(survivingBytes + payload.Length - previous.Length);
			}
			stage = "flush";
			await spool.FinishWritesAsync(token);
			packingStart = Stopwatch.GetTimestamp();
			stage = "pack";
			if (resolved.Count > maxRecords)
			{
				throw new PartitionCapacityException($"Disk rebuild has {resolved.Count} records, exceeding the partition limit of {maxRecords}.");
			}
			PartitionBuildArray<KeyValuePair<DataStorePartitionKey, PartitionSpoolEntry>> sorted = resolved.TakeEntries(token);
			token.ThrowIfCancellationRequested();
			sorted.Sort(static (left, right) => left.Key.CompareTo(right.Key), token);
			token.ThrowIfCancellationRequested();
			long bytes = await packAndPublish(sorted, spool, token);
			succeeded = true;
			return bytes;
		}
		catch (Exception ex) when (ex is not OperationCanceledException || !token.IsCancellationRequested)
		{
			logger.LogWarning(ex, "Disk-backed rebuild failed during {Stage} after staging {SpoolBytes} bytes with {SurvivingPayloadBytes} surviving payload bytes",
				stage, spool?.BytesWritten ?? 0, survivingBytes);
			throw;
		}
		finally
		{
			long end = Stopwatch.GetTimestamp();
			KeyValuePair<string, object?> outcome = new("outcome", succeeded ? "success" : "failure");
			s_spoolBytes.Record(spool?.BytesWritten ?? 0, outcome);
			s_survivingBytes.Record(survivingBytes, outcome);
			s_stagingDuration.Record(Stopwatch.GetElapsedTime(start, packingStart == 0 ? end : packingStart).TotalSeconds, outcome);
			if (packingStart != 0)
			{
				s_packingDuration.Record(Stopwatch.GetElapsedTime(packingStart, end).TotalSeconds, outcome);
			}
			spool?.Dispose();
		}
	}
}
