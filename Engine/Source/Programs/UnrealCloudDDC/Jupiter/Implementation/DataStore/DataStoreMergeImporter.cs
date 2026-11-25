// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Controllers;
using Jupiter.Implementation;

namespace Jupiter.DataStore;

/// <summary>Imports complete segments into regional logs and records local completion receipts.</summary>
public sealed class DataStoreMergeImporter : IDisposable
{
	private readonly IDataStoreTableService _tables;
	private readonly DataStoreTable<DataStoreImportReceipt> _receipts;
	private readonly DataStoreMutationLock _partitions = new();
	private readonly ILeaderElection? _election;

	public DataStoreMergeImporter(IDataStoreTableService tables, ILeaderElection? election = null)
	{
		_tables = tables;
		_receipts = tables.GetLocalTableByType<DataStoreImportReceipt>();
		_election = election;
	}

	internal bool SupportsTable(TableType type) => _tables.SupportsMerging(type);

	/// <summary>Returns true only for a newly completed segment, including one containing only merge no-ops.</summary>
	/// <remarks>The callback runs after each acknowledged merge, before the receipt, while holding the partition lease. It must not reenter this importer.</remarks>
	public async Task<bool> ImportAsync(string source, DataStoreSegmentReplicationLogEvent segment,
		Func<FileInfo, CancellationToken, Task<bool>> download, Action<DataStoreMergeOutcome>? onRecordMerged, CancellationToken cancellationToken)
	{
		ArgumentException.ThrowIfNullOrEmpty(source);
		if (!SupportsTable(segment.Type))
		{
			throw new NotSupportedException("This table does not support merge imports.");
		}
		DataStorePartitionKey partition = DataStoreImportReceipt.CreateKey(segment.Type.ToString(), segment.Keyspace.ToString(), segment.Prefix);
		using IDisposable lease = await _partitions.AcquireAsync(partition, cancellationToken);
		CheckLeadership(cancellationToken);
		DataStorePartitionKey receiptKey = DataStoreImportReceipt.CreateKey(source, segment.Type.ToString(), segment.Keyspace.ToString(), segment.Prefix, segment.SegmentId.ToString());
		string receiptPrefix = receiptKey.ToString()[..2];
		DataStorePartitionValue? receipt = await _receipts.ReadWithoutRefreshAsync(segment.Keyspace, receiptPrefix, receiptKey, cancellationToken);
		if (receipt.HasValue && !receipt.Value.IsDeleted())
		{
			DataStoreImportReceipt.Deserialize(receipt.Value.GetFirstRow(), out DataStoreImportReceipt completion);
			if (completion.IsCheckpoint)
			{
				throw new InvalidDataException("Expected a segment completion receipt, found a replication checkpoint.");
			}
			return false;
		}
		FileInfo temporary = new(Path.Combine(Path.GetTempPath(), $"datastore-merge-{Guid.NewGuid():N}.bulk"));
		try
		{
			if (!await download(temporary, cancellationToken))
			{
				return false;
			}
			temporary.Refresh();
			if (segment.Size < CbObjectStreamHeader.HeaderSize || temporary.Length != segment.Size)
			{
				throw new InvalidDataException("Downloaded DataStore segment does not match its advertised size.");
			}
			await using FileStream stream = new(temporary.FullName, FileMode.Open, FileAccess.Read, FileShare.Read, 65536, FileOptions.Asynchronous | FileOptions.SequentialScan);
			await using DataStoreObjectStreamReader reader = new(stream, 65536, segment.Keyspace, segment.Type, segment.Prefix, segment.SegmentId);
			await foreach ((DataStorePartitionKey key, byte[] payload) in reader.GetCompleteObjectBuffersAsync(cancellationToken))
			{
				CheckLeadership(cancellationToken);
				DataStoreMergeOutcome outcome = await _tables.MergeAsync(segment.Type, segment.Keyspace, segment.Prefix, key, payload, cancellationToken);
				onRecordMerged?.Invoke(outcome);
			}
			CheckLeadership(cancellationToken);
			// Each merge awaited its normal log/Redis acknowledgement. No object-store flush barrier is required.
			await _receipts.InsertAsync(segment.Keyspace, receiptPrefix, receiptKey, new(), true, cancellationToken);
			return true;
		}
		finally
		{
			File.Delete(temporary.FullName);
		}
	}

	private void CheckLeadership(CancellationToken token)
	{
		token.ThrowIfCancellationRequested();
		if (_election != null && !_election.IsThisInstanceLeader())
		{
			throw new OperationCanceledException("DataStore merge importer lost leadership.", token);
		}
	}

	public void Dispose() => _partitions.Dispose();
}
