// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Text.Json;
using EpicGames.Core;

namespace Jupiter.DataStore;

/// <summary>A completed physical source segment or local replicator checkpoint. Identity lives in the scoped table key.</summary>
internal readonly record struct DataStoreImportReceipt : IDataStoreTableObject<DataStoreImportReceipt>
{
	internal const string CheckpointPrefix = "checkpoint-";
	public bool IsCheckpoint { get; init; }
	public string? LastBucket { get; init; }
	public Guid WriteId { get; init; }

	public static byte[] Serialize(DataStoreImportReceipt self)
	{
		if (!self.IsCheckpoint)
		{
			return new byte[] { 1 };
		}
		byte[] bucket = JsonSerializer.SerializeToUtf8Bytes(self.LastBucket);
		byte[] payload = new byte[17 + bucket.Length];
		payload[0] = 2;
		self.WriteId.TryWriteBytes(payload.AsSpan(1, 16));
		bucket.CopyTo(payload, 17);
		return payload;
	}

	public static void Deserialize(byte[] payload, out DataStoreImportReceipt record)
	{
		if (payload.Length == 1 && payload[0] == 1)
		{
			record = new();
			return;
		}
		if (payload.Length <= 17 || payload[0] != 2)
		{
			throw new InvalidDataException("Invalid DataStore import receipt.");
		}
		try
		{
			record = new() { IsCheckpoint = true, WriteId = new Guid(payload.AsSpan(1, 16)), LastBucket = JsonSerializer.Deserialize<string>(payload.AsSpan(17)) };
		}
		catch (JsonException exception)
		{
			throw new InvalidDataException("Invalid DataStore replication checkpoint.", exception);
		}
	}
	public static bool HasSortKey() => false;
	public static byte[] GetSortKey(DataStoreImportReceipt self) => Array.Empty<byte>();

	internal static DataStorePartitionKey CreateKey(params string[] components)
		=> new(IoHash.Compute(JsonSerializer.SerializeToUtf8Bytes(components)).ToByteArray());

	internal static bool IsCheckpointPartition(TableType type, string prefix)
		=> type == TableType.ImportReceipt && prefix.StartsWith(CheckpointPrefix, StringComparison.Ordinal);
}
