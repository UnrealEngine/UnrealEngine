// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Serialization;
using Jupiter.Common;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Microsoft.Extensions.DependencyInjection;

namespace Jupiter.DataStore;

public interface IDataStoreTableService
{
	DataStoreTable<T> GetTableByType<T>() where T : class;
	IEnumerable<string> GetTableTypes();
	Task HydratePrefixAsync(string type, KeyspaceId keyspace, string prefix, CancellationToken cancellationToken);
}

public class DataStoreTableService : IDataStoreTableService
{
	private readonly IServiceProvider _provider;
	private readonly ConcurrentDictionary<string, object> _tables = new ConcurrentDictionary<string, object>();
	private readonly ConcurrentDictionary<string, string> _typeToName = new ConcurrentDictionary<string, string>();

	private readonly DataStoreTable<DataStoreBlobRecord> _blobTable;
	private IReferenceResolver? _referenceResolver = null;

	public DataStoreTableService(IServiceProvider provider)
	{
		_provider = provider;

		// define the schema
		_blobTable = AddTableOfType<DataStoreBlobRecord>("blob");
		AddTableOfType<DataStoreCidRecord>("cid");
		AddTableOfType<DataStoreRefRecord>("ref", OnRefWrittenAsync);
	}

	private async Task OnRefWrittenAsync(KeyspaceId keyspace, DataStoreRefRecord record)
	{
		NamespaceId ns = keyspace.ToNamespaceId();
		if (record.Blob.Length == 0)
		{
			throw new NotImplementedException("TODO: None inlined refs not supported");
		}
		CbObject cb = new CbObject(record.Blob);
		_referenceResolver ??= _provider.GetRequiredService<IReferenceResolver>();

		IAsyncEnumerable<BlobId> referencedBlobsEnumerable = _referenceResolver.GetReferencedBlobsAsync(ns, cb);
		await foreach (BlobId blobId in referencedBlobsEnumerable)
		{
			// make sure all referenced blobs are updated
			await _blobTable.FindAsync(keyspace, DataStoreBlobIndex.CalculatePrefix(blobId), DataStoreBlobRecord.GetPartitionKey(blobId), CancellationToken.None);
		}
	}
	public async Task HydratePrefixAsync(string type, KeyspaceId keyspace, string prefix, CancellationToken cancellationToken)
	{
		switch (type)
		{
			case "ref":
				await HydrateTableByTypeAsync<DataStoreRefRecord>(keyspace, prefix, cancellationToken);
				break;
			case "blob":
				await HydrateTableByTypeAsync<DataStoreBlobRecord>(keyspace, prefix, cancellationToken);
				break;
			case "cid":
				await HydrateTableByTypeAsync<DataStoreCidRecord>(keyspace, prefix, cancellationToken);
				break;
			default:
				throw new NotImplementedException($"Unknown table type {type}");
		}
	}

	private DataStoreTable<T> AddTableOfType<T>(string key, Func<KeyspaceId, T, Task>? onRecordUpdated = null) where T : class
	{
		DataStoreTable<T> table = new DataStoreTable<T>(_provider, key, onRecordUpdated);
		string typeName = typeof(T).Name;
		if (!_tables.TryAdd(key, table))
		{
			throw new Exception($"Table with key {key} already added");
		}

		if (!_typeToName.TryAdd(typeName, key))
		{
			throw new Exception($"Table with type {typeName} already added");
		}

		return table;
	}

	private Task HydrateTableByTypeAsync<T>(KeyspaceId keyspace, string prefix, CancellationToken cancellationToken) where T : class
	{
		DataStoreTable<T> table = GetTableByType<T>();
		return table.HydratePrefixAsync(keyspace, prefix, cancellationToken);
	}

	public DataStoreTable<T> GetTableByType<T>() where T : class
	{
		string typeName = typeof(T).Name;
		if (_typeToName.TryGetValue(typeName, out string? tableName))
		{
			if (_tables.TryGetValue(tableName, out object? o))
			{
				if (o is DataStoreTable<T> table)
				{
					return table;
				}
				else
				{
					throw new InvalidCastException($"Table {tableName} not convertible to type {typeName}");
				}
			}
		}

		throw new Exception($"Failed to find table of type {typeName}");
	}

	public IEnumerable<string> GetTableTypes()
	{
		return _tables.Keys;
	}
}