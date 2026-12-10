// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.AspNet;
using EpicGames.Serialization;
using Jupiter.Common;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Microsoft.AspNetCore.Authorization;
using Microsoft.AspNetCore.Http;
using Microsoft.AspNetCore.Mvc;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;
using OpenTelemetry.Trace;
using StackExchange.Redis;

namespace Jupiter.Controllers;

[ApiController]
[Authorize]
[InternalApiFilter]
[Route("api/v2/datastore/{table}")]
[ProducesResponseType(typeof(ProblemDetails), 400)]
[ProducesResponseType(typeof(ProblemDetails), 404)]
[ProducesResponseType(typeof(ProblemDetails), 503)]
public class DataStoreController : ControllerBase
{
	private readonly IDataStoreTableService _tables;
	private readonly IRequestHelper _requestHelper;
	private readonly IOptionsMonitor<DataStoreSettings> _settings;
	private readonly ILogger<DataStoreController> _logger;

	public DataStoreController(IDataStoreTableService tables, IRequestHelper requestHelper, IOptionsMonitor<DataStoreSettings> settings, ILogger<DataStoreController> logger)
	{
		_tables = tables;
		_requestHelper = requestHelper;
		_settings = settings;
		_logger = logger;
	}

	[HttpGet("{keyspace}/{prefix}/{key}")]
	[ProducesResponseType(typeof(DataStoreRecordResponse), 200)]
	public async Task<IActionResult> GetAsync(string table, string keyspace, string prefix, string key, [FromQuery] DataStoreReadOptions options, CancellationToken cancellationToken)
	{
		ActionResult? access = await _requestHelper.HasAccessForGlobalOperationsAsync(User, [JupiterAclAction.ReadDataStore]);
		if (access != null)
		{
			return access;
		}
		IActionResult? error = ValidateAddress(table, keyspace, prefix, key);
		if (error != null)
		{
			return error;
		}
		Response.Headers.CacheControl = "no-store";
		try
		{
			return table switch
			{
				"ref" => await FindAsync<DataStoreRefRecord>(keyspace, prefix, key, options, cancellationToken),
				"blob" => await FindAsync<DataStoreBlobRecord>(keyspace, prefix, key, options, cancellationToken),
				"cid" => await FindAsync<DataStoreCidRecord>(keyspace, prefix, key, options, cancellationToken),
				_ => throw new InvalidOperationException("Unexpected table."),
			};
		}
		catch (PartitionStateIncompleteException)
		{
			return Error(503, "incomplete_state", "The partition cannot answer this lookup consistently.");
		}
		catch (Exception exception) when (exception is RemoteServiceException or IOException or RedisException or RedisTimeoutException or PartitionCapacityException or PartitionStateIncompleteException)
		{
			return Unavailable(exception);
		}
	}

	[HttpPut("{keyspace}/{prefix}/{key}")]
	[DisableRequestSizeLimit]
	[ProducesResponseType(204)]
	public async Task<IActionResult> PutAsync(string table, string keyspace, string prefix, string key, CancellationToken cancellationToken)
	{
		ActionResult? access = await _requestHelper.HasAccessForGlobalOperationsAsync(User, [JupiterAclAction.WriteDataStore]);
		if (access != null)
		{
			return access;
		}
		IActionResult? error = ValidateAddress(table, keyspace, prefix, key);
		if (error != null)
		{
			return error;
		}
		try
		{
			ActionResult<DataStorePutRequest> body = await ReadRequestAsync<DataStorePutRequest>(cancellationToken);
			if (body.Result != null)
			{
				return body.Result;
			}
			DataStorePutRequest request = body.Value!;
			return table switch
			{
				"ref" => await InsertAsync<DataStoreRefRecord>(keyspace, prefix, key, request, cancellationToken),
				"blob" => await InsertAsync<DataStoreBlobRecord>(keyspace, prefix, key, request, cancellationToken),
				"cid" => await InsertAsync<DataStoreCidRecord>(keyspace, prefix, key, request, cancellationToken),
				_ => throw new InvalidOperationException("Unexpected table."),
			};
		}
		catch (Exception exception) when (exception is RemoteServiceException or IOException or RedisException or RedisTimeoutException or PartitionCapacityException or PartitionStateIncompleteException)
		{
			return Unavailable(exception);
		}
	}

	[HttpDelete("{keyspace}/{prefix}/{key}")]
	[ProducesResponseType(204)]
	public async Task<IActionResult> DeleteAsync(string table, string keyspace, string prefix, string key, CancellationToken cancellationToken)
	{
		ActionResult? access = await _requestHelper.HasAccessForGlobalOperationsAsync(User, [JupiterAclAction.WriteDataStore]);
		if (access != null)
		{
			return access;
		}
		IActionResult? error = ValidateAddress(table, keyspace, prefix, key);
		if (error != null)
		{
			return error;
		}
		try
		{
			return table switch
			{
				"ref" => await DeleteRefAsync(keyspace, prefix, key, cancellationToken),
				"blob" => await DeleteAsync<DataStoreBlobRecord>(keyspace, prefix, key, cancellationToken),
				"cid" => Error(400, "unsupported_operation", "CID deletion requires tombstone support."),
				_ => throw new InvalidOperationException("Unexpected table."),
			};
		}
		catch (Exception exception) when (exception is RemoteServiceException or IOException or RedisException or RedisTimeoutException or PartitionCapacityException or PartitionStateIncompleteException)
		{
			return Unavailable(exception);
		}
	}

	[HttpPost("{keyspace}/{prefix}/{key}/refresh")]
	[ProducesResponseType(204)]
	public async Task<IActionResult> RefreshAsync(string table, string keyspace, string prefix, string key, CancellationToken cancellationToken)
	{
		ActionResult? access = await _requestHelper.HasAccessForGlobalOperationsAsync(User, [JupiterAclAction.WriteDataStore]);
		if (access != null)
		{
			return access;
		}
		IActionResult? error = ValidateAddress(table, keyspace, prefix, key);
		if (error != null)
		{
			return error;
		}
		try
		{
			return table switch
			{
				"ref" => await RefreshAsync<DataStoreRefRecord>(keyspace, prefix, key, cancellationToken),
				"blob" => await RefreshAsync<DataStoreBlobRecord>(keyspace, prefix, key, cancellationToken),
				"cid" => await RefreshAsync<DataStoreCidRecord>(keyspace, prefix, key, cancellationToken),
				_ => throw new InvalidOperationException("Unexpected table."),
			};
		}
		catch (Exception exception) when (exception is RemoteServiceException or IOException or RedisException or RedisTimeoutException or PartitionCapacityException or PartitionStateIncompleteException)
		{
			return Unavailable(exception);
		}
	}

	[HttpPost("{keyspace}/{prefix}/merge")]
	[DisableRequestSizeLimit]
	[ProducesResponseType(typeof(DataStoreMergeResponse), 200)]
	public async Task<IActionResult> MergeAsync(string table, string keyspace, string prefix, CancellationToken cancellationToken)
	{
		ActionResult? access = await _requestHelper.HasAccessForGlobalOperationsAsync(User, [JupiterAclAction.WriteDataStore]);
		if (access != null)
		{
			return access;
		}
		IActionResult? error = ValidateAddress(table, keyspace, prefix, null);
		if (error != null)
		{
			return error;
		}
		try
		{
			ActionResult<DataStoreMergeRequest> body = await ReadRequestAsync<DataStoreMergeRequest>(cancellationToken);
			if (body.Result != null)
			{
				return body.Result;
			}
			DataStoreMergeRequest request = body.Value!;
			return table switch
			{
				"ref" => await MergeAsync<DataStoreRefRecord>(keyspace, prefix, request, cancellationToken),
				"cid" => await MergeAsync<DataStoreCidRecord>(keyspace, prefix, request, cancellationToken),
				_ => Error(400, "unsupported_operation", "This table does not support merge."),
			};
		}
		catch (Exception exception) when (exception is RemoteServiceException or IOException or RedisException or RedisTimeoutException or PartitionCapacityException or PartitionStateIncompleteException)
		{
			return Unavailable(exception);
		}
	}

	private async Task<ActionResult<T>> ReadRequestAsync<T>(CancellationToken cancellationToken) where T : class
	{
		T? request;
		try
		{
			if (Request.HasJsonContentType())
			{
				JsonSerializerOptions options = HttpContext.RequestServices.GetRequiredService<IOptions<JsonOptions>>().Value.JsonSerializerOptions;
				request = await Request.ReadFromJsonAsync<T>(options, cancellationToken);
			}
			else if (Microsoft.Net.Http.Headers.MediaTypeHeaderValue.TryParse(Request.ContentType, out Microsoft.Net.Http.Headers.MediaTypeHeaderValue? contentType)
				&& string.Equals(contentType.MediaType.Value, CustomMediaTypeNames.UnrealCompactBinary, StringComparison.OrdinalIgnoreCase))
			{
				await using MemoryStream stream = new MemoryStream();
				await Request.Body.CopyToAsync(stream, cancellationToken);
				CbField field = new CbField(stream.ToArray());
				if (!field.IsObject())
				{
					return Error(400, "invalid_request", "A request object is required.");
				}
				request = CbSerializer.Deserialize<T>(field);
			}
			else
			{
				return Error(415, "unsupported_media_type", "Expected JSON or Compact Binary.");
			}
		}
		catch (Exception exception) when (exception is JsonException or CbException or ArgumentException or InvalidDataException or OverflowException or IndexOutOfRangeException)
		{
			return Error(400, "invalid_request", "The request body is invalid.");
		}
		if (request == null || !TryValidateModel(request))
		{
			return Error(400, "invalid_request", "A valid request object is required.");
		}
		return request;
	}

	private async Task<IActionResult> FindAsync<T>(string keyspace, string prefix, string key, DataStoreReadOptions options, CancellationToken cancellationToken) where T : struct, IDataStoreTableObject<T>
	{
		IDataStoreTable<T> local = _tables.GetLocalTableByType<T>();
		DataStoreRecordView record = await local.FindAsync(new KeyspaceId(keyspace), prefix, ParseKey(key),
			options.ConsistentRead, options.ThrowOnIncompleteState, options.IncludePayload, options.Refresh, cancellationToken);
		if (!record.Found)
		{
			return Error(404, "record_not_found", "DataStore record was not found.");
		}
		if (!options.IncludePayload)
		{
			ReadOnlyMemory<byte> header = record.Header;
			if (record.Payload != null)
			{
				header = record.Payload.AsMemory(0, T.PayloadHeaderLength > 0 ? T.PayloadHeaderLength : record.Payload.Length);
			}
			return Ok(new DataStoreRecordResponse { Header = header, IsFinalized = record.IsFinalized, SerializedLength = record.SerializedLength });
		}
		return Ok(new DataStoreRecordResponse { Payload = record.Payload, IsFinalized = record.IsFinalized, SerializedLength = record.SerializedLength });
	}

	private async Task<IActionResult> InsertAsync<T>(string keyspace, string prefix, string key, DataStorePutRequest request, CancellationToken cancellationToken) where T : struct, IDataStoreTableObject<T>
	{
		IActionResult? error = Decode(request.Payload, out T record);
		if (error != null)
		{
			return error;
		}
		await _tables.GetLocalTableByType<T>().InsertAsync(new KeyspaceId(keyspace), prefix, ParseKey(key), record, request.IsFinalized!.Value, cancellationToken);
		return NoContent();
	}

	private async Task<IActionResult> DeleteRefAsync(string keyspace, string prefix, string key, CancellationToken cancellationToken)
	{
		DataStoreRefRecord tombstone = new DataStoreRefRecord
		{
			Blob = Array.Empty<byte>(),
			Metadata = DataStoreMergeMetadata.CreateMutation(DateTime.UtcNow, isDeleted: true),
		};
		await _tables.GetLocalTableByType<DataStoreRefRecord>().InsertAsync(new KeyspaceId(keyspace), prefix, ParseKey(key), tombstone, false, cancellationToken);
		return NoContent();
	}

	private async Task<IActionResult> DeleteAsync<T>(string keyspace, string prefix, string key, CancellationToken cancellationToken) where T : struct, IDataStoreTableObject<T>
	{
		await _tables.GetLocalTableByType<T>().DeleteAsync(new KeyspaceId(keyspace), prefix, ParseKey(key), cancellationToken);
		return NoContent();
	}

	private async Task<IActionResult> RefreshAsync<T>(string keyspace, string prefix, string key, CancellationToken cancellationToken) where T : struct, IDataStoreTableObject<T>
	{
		IDataStoreTable<T> local = _tables.GetLocalTableByType<T>();
		bool found = await local.EnsureRefreshAsync(new KeyspaceId(keyspace), prefix, ParseKey(key), onRequestPath: false, cancellationToken);
		return found ? NoContent() : Error(404, "record_not_found", "DataStore record was not found.");
	}

	private async Task<IActionResult> MergeAsync<T>(string keyspace, string prefix, DataStoreMergeRequest request, CancellationToken cancellationToken) where T : struct, IDataStoreTableObject<T>
	{
		if (request.Records == null || request.Records.Length == 0)
		{
			return Error(400, "invalid_request", "A nonempty records array is required.");
		}
		TelemetrySpan span = Tracer.CurrentSpan;
		span.SetAttribute("request_count", request.Records.Length);
		T[] records = new T[request.Records.Length];
		DataStorePartitionKey[] keys = new DataStorePartitionKey[records.Length];
		for (int index = 0; index < records.Length; index++)
		{
			cancellationToken.ThrowIfCancellationRequested();
			DataStoreMergeEntry entry = request.Records[index];
			if (entry == null || !IsKey(entry.Key))
			{
				return Error(400, "invalid_request", "Each record requires a 40-digit hexadecimal key.");
			}
			IActionResult? error = Decode(entry.Payload, out records[index]);
			if (error != null)
			{
				return error;
			}
			keys[index] = ParseKey(entry.Key);
		}
		DataStoreTable<T> local = _tables.GetLocalTableByType<T>();
		bool[] changed = new bool[records.Length];
		bool[] inserted = new bool[records.Length];
		int insertedCount = 0;
		int updatedCount = 0;
		for (int index = 0; index < records.Length; index++)
		{
			cancellationToken.ThrowIfCancellationRequested();
			string? warning = T.GetImportWarning(records[index]);
			if (warning != null)
			{
				_logger.LogWarning("Importing {RecordType} record {Keyspace}/{Prefix}/{Key} with inconsistent source data: {Warning}", typeof(T).Name, keyspace, prefix, keys[index], warning);
			}
			DataStoreMergeOutcome outcome = await local.MergeAsync(new KeyspaceId(keyspace), prefix, keys[index], T.WithStorageState(records[index], true), cancellationToken);
			changed[index] = outcome != DataStoreMergeOutcome.NoOp;
			inserted[index] = outcome == DataStoreMergeOutcome.Inserted;
			if (outcome == DataStoreMergeOutcome.Inserted)
			{
				insertedCount++;
			}
			else if (outcome == DataStoreMergeOutcome.Updated)
			{
				updatedCount++;
			}
		}
		span.SetAttribute("inserted_count", insertedCount);
		span.SetAttribute("updated_count", updatedCount);
		return Ok(new DataStoreMergeResponse { Changed = changed, Inserted = inserted });
	}

	private IActionResult? Decode<T>(ReadOnlyMemory<byte> payload, out T record) where T : struct, IDataStoreTableObject<T>
	{
		record = default;
		// An absent CB binary field is default memory; an explicitly empty binary field retains its input buffer.
		if (payload.Equals(default(ReadOnlyMemory<byte>)))
		{
			return Error(400, "invalid_request", "A native payload is required.");
		}
		if (payload.Length > FilesystemDataStoreTableLog.MaxObjectSize)
		{
			return Error(400, "invalid_payload", $"The native record exceeds {FilesystemDataStoreTableLog.MaxObjectSize} bytes.");
		}
		try
		{
			if (typeof(T) == typeof(DataStoreBlobRecord) && payload.Length != DataStoreBlobRecord.SerializedLength)
			{
				throw new InvalidDataException("Invalid serialized Blob record length.");
			}
			T.Deserialize(payload.ToArray(), out record);
		}
		catch (Exception exception) when (exception is InvalidDataException or ArgumentException)
		{
			return Error(400, "invalid_payload", "The native record is invalid.");
		}
		return null;
	}

	private static DataStorePartitionKey ParseKey(string key) => new DataStorePartitionKey(Convert.FromHexString(key));

	private IActionResult? ValidateAddress(string table, string keyspace, string prefix, string? key)
	{
		TableType? type = table switch { "ref" => TableType.Ref, "blob" => TableType.Blob, "cid" => TableType.Cid, _ => null };
		if (type == null)
		{
			return Error(404, "unknown_table", "This table is not available through the native API.");
		}
		if (!StringId.TryParse(keyspace, out _) || prefix.Length > 256 || !DataStoreReplicationPartition.IsValidPathComponent(keyspace) ||
			!DataStoreReplicationPartition.IsValidPathComponent(prefix) || (key != null && !IsKey(key)))
		{
			return Error(400, "invalid_address", "Invalid native table address.");
		}
		if (!_settings.CurrentValue.Enabled || !_tables.IsLocal(type.Value))
		{
			return Error(503, "table_unavailable", "This process does not execute this DataStore table locally.");
		}
		if (type == TableType.Ref && !_settings.CurrentValue.RefMergeWritesEnabled)
		{
			return Error(503, "table_unavailable", "Remote Ref operations require merge-aware Ref writes.");
		}
		return null;
	}

	private ObjectResult Unavailable(Exception exception)
	{
		_logger.LogWarning(exception, "Native DataStore operation failed");
		return Error(503, exception switch
		{
			PartitionStateIncompleteException => "incomplete_state",
			PartitionAdmissionException or PartitionCapacityException => "admission_overload",
			_ => "dependency_failure",
		}, "The native table operation could not complete.");
	}

	private ObjectResult Error(int status, string type, string title) => Problem(statusCode: status, type: type, title: title);
	private static bool IsKey(string? value) => value is { Length: 40 } && value.All(Uri.IsHexDigit);
}
