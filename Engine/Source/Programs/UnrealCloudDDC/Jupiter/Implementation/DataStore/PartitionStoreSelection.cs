// Copyright Epic Games, Inc. All Rights Reserved.

namespace Jupiter.DataStore;

/// <summary>Restart-selected in-memory engine and immutable layout shared by every partition of a table.</summary>
internal sealed record PartitionStoreSelection(PartitionStoreEngine Engine, BlockPartitionStoreOptions BlockOptions)
{
	internal static PartitionStoreSelection Resolve(DataStoreSettings settings, bool hasSortKey, bool? compactEnabled = null)
	{
		if (settings.BlockPartitions.Enabled && !settings.BlockPartitions.HasValidLimits())
		{
			throw new System.ArgumentException("Invalid Block partition admission limits.", nameof(settings));
		}
		PartitionStoreEngine engine = !(compactEnabled ?? settings.CompactPartitionsEnabled) || hasSortKey
			? PartitionStoreEngine.Dictionary
			: settings.BlockPartitions.Enabled ? PartitionStoreEngine.Block : PartitionStoreEngine.Compact;
		return new(engine, new BlockPartitionStoreOptions
		{
			TargetBlockBytes = 4 * 1024 * 1024,
			MaxBlockRecords = 16384,
			MaxPublishRecords = 256,
			HandoffToReaders = true,
			HandoffOnlyOnContention = false,
			MaxPendingBytes = settings.BlockPartitions.PendingBytes,
			MaxPendingEntries = settings.BlockPartitions.PendingEntries,
		});
	}
}

internal enum PartitionStoreEngine
{
	Dictionary,
	Compact,
	Block,
}
