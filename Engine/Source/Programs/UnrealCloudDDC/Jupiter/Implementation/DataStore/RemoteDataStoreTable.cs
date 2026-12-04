// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.IO;
using System.Net;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.AspNet;
using EpicGames.Serialization;
using Jupiter.Common;
using Jupiter.Controllers;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Microsoft.AspNetCore.Mvc;
using Microsoft.Extensions.Options;
using OpenTelemetry.Trace;

namespace Jupiter.DataStore;

/// <summary>Native record operations on a service-owned table, without worker-side table residency.</summary>
public sealed class RemoteDataStoreTable<T> : IDataStoreTable<T> where T : struct, IDataStoreTableObject<T>
{
	private static readonly JsonSerializerOptions s_jsonOptions = new JsonSerializerOptions(JsonSerializerDefaults.Web);
	private readonly DataStoreRequestPolicy? _requestPolicy;
	private readonly IHttpClientFactory _clients;
	private readonly IServiceCredentials _credentials;
	private readonly Tracer _tracer;
	private readonly TableType _type;
	private readonly Uri _endpoint;

	public RemoteDataStoreTable(TableType type, IHttpClientFactory clients, IServiceCredentials credentials, IOptionsMonitor<DataStoreSettings> settings, Tracer tracer, DataStoreRequestPolicy? requestPolicy = null)
	{
		_requestPolicy = requestPolicy;
		string table = type switch
		{
			TableType.Blob when typeof(T) == typeof(DataStoreBlobRecord) => "blob",
			TableType.Cid when typeof(T) == typeof(DataStoreCidRecord) => "cid",
			TableType.Ref when typeof(T) == typeof(DataStoreRefRecord) => "ref",
			_ => throw new ArgumentException("This record type is not supported by the remote table.", nameof(type)),
		};
		DataStoreSettings configuration = settings.CurrentValue;
		Uri? endpoint = configuration.RemoteEndpoint;
		if (endpoint == null || !endpoint.IsAbsoluteUri || (endpoint.Scheme != Uri.UriSchemeHttp && endpoint.Scheme != Uri.UriSchemeHttps) ||
			endpoint.Query.Length != 0 || endpoint.Fragment.Length != 0 || endpoint.UserInfo.Length != 0)
		{
			throw new InvalidOperationException("DataStore.RemoteEndpoint must be an absolute HTTP(S) base URL without credentials, query or fragment.");
		}
		if (type == TableType.Ref && !configuration.RefMergeWritesEnabled)
		{
			throw new InvalidOperationException("Remote Ref execution requires DataStore.RefMergeWritesEnabled.");
		}
		_endpoint = new Uri(new Uri(endpoint.AbsoluteUri.TrimEnd('/') + "/"), "api/v2/datastore/" + table + "/");
		_type = type;
		_clients = clients;
		_credentials = credentials;
		_tracer = tracer;
	}

	public Task<DataStoreRecordView> FindAsync(KeyspaceId keyspace, string prefix, DataStorePartitionKey key, bool consistentRead = false,
		bool throwOnIncompleteState = false, bool includePayload = true, bool refresh = true, CancellationToken cancellationToken = default)
		=> ExecuteAsync("find", HttpMethod.Get, keyspace, prefix,
			$"{FormatKey(key)}?consistentRead={consistentRead}&throwOnIncompleteState={throwOnIncompleteState}&includePayload={includePayload}&refresh={refresh}",
			null, HttpStatusCode.OK, (response, bytes) => ReadRecord(ReadModel<DataStoreRecordResponse>(response, bytes), includePayload), cancellationToken);

	public async Task InsertAsync(KeyspaceId keyspace, string prefix, DataStorePartitionKey key, T record, bool isFinalized, CancellationToken cancellationToken)
		=> await ExecuteAsync("insert", HttpMethod.Put, keyspace, prefix, FormatKey(key),
			() => Content(new DataStorePutRequest { Payload = T.Serialize(record), IsFinalized = isFinalized }), HttpStatusCode.NoContent, (_, _) => true, cancellationToken);

	public async Task DeleteAsync(KeyspaceId keyspace, string prefix, DataStorePartitionKey key, CancellationToken cancellationToken)
		=> await ExecuteAsync("delete", HttpMethod.Delete, keyspace, prefix, FormatKey(key), null, HttpStatusCode.NoContent, (_, _) => true, cancellationToken);

	public async Task<bool> EnsureRefreshAsync(KeyspaceId keyspace, string prefix, DataStorePartitionKey key, bool onRequestPath, CancellationToken cancellationToken)
		=> await ExecuteAsync("refresh", HttpMethod.Post, keyspace, prefix, FormatKey(key) + "/refresh", null, HttpStatusCode.NoContent, (_, _) => true, cancellationToken);

	public Task<DataStoreMergeOutcome> MergeAsync(KeyspaceId keyspace, string prefix, DataStorePartitionKey key, T record, CancellationToken cancellationToken)
		=> ExecuteAsync("merge", HttpMethod.Post, keyspace, prefix, "merge", () => Content(new DataStoreMergeRequest
		{
			Records = [new DataStoreMergeEntry { Key = FormatKey(key), Payload = T.Serialize(record) }],
		}), HttpStatusCode.OK, (response, bytes) =>
		{
			DataStoreMergeResponse result = ReadModel<DataStoreMergeResponse>(response, bytes);
			if (result.Changed is not { Length: 1 })
			{
				throw new InvalidDataException("Expected one remote merge result.");
			}
			if (result.Inserted == null)
			{
				return result.Changed[0] ? DataStoreMergeOutcome.Changed : DataStoreMergeOutcome.NoOp;
			}
			if (result.Inserted.Length != 1 || (result.Inserted[0] && !result.Changed[0]))
			{
				throw new InvalidDataException("Invalid remote merge insertion result.");
			}
			return !result.Changed[0] ? DataStoreMergeOutcome.NoOp :
				result.Inserted[0] ? DataStoreMergeOutcome.Inserted : DataStoreMergeOutcome.Updated;
		}, cancellationToken);

	private async Task<TResult> ExecuteAsync<TResult>(string operation, HttpMethod method, KeyspaceId keyspace, string prefix, string suffix,
		Func<HttpContent>? content, HttpStatusCode expectedStatus, Func<HttpResponseMessage, byte[], TResult> read, CancellationToken cancellationToken)
	{
		bool dataStoreOnly = _requestPolicy?.UseDataStore == true;
		if (!DataStoreReplicationPartition.IsValidPathComponent(keyspace.ToString()))
		{
			throw new ArgumentException("Invalid remote keyspace.", nameof(keyspace));
		}
		if (!DataStoreReplicationPartition.IsValidPathComponent(prefix))
		{
			throw new ArgumentException("Invalid remote prefix.", nameof(prefix));
		}
		using DataStoreOperation scope = _tracer.BeginDataStoreOperation("datastore.remote." + operation)
			.SetAttribute("table", _type.ToString()).SetAttribute("keyspace", keyspace.ToString()).SetAttribute("prefix", prefix).SetAttribute("outcome", "error");
		using HttpClient client = _clients.CreateClient("DataStore");
		using CancellationTokenSource deadline = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
		deadline.CancelAfter(client.Timeout);
		CancellationToken token = deadline.Token;
		try
		{
			token.ThrowIfCancellationRequested();
			string? credential;
			try
			{
				credential = await _credentials.GetTokenAsync(token);
			}
			catch (Exception exception) when (exception is not OperationCanceledException)
			{
				throw new RemoteServiceException("Remote DataStore credential acquisition failed.", exception);
			}
			using HttpRequestMessage request = new HttpRequestMessage(method, new Uri(_endpoint,
				$"{Uri.EscapeDataString(keyspace.ToString())}/{Uri.EscapeDataString(prefix)}/{suffix}"));
			if (!string.IsNullOrEmpty(credential))
			{
				request.Headers.Authorization = new AuthenticationHeaderValue(_credentials.GetAuthenticationScheme(), credential);
			}
			if (dataStoreOnly)
			{
				request.Headers.Add(CommonHeaders.ForceDataStore, "true");
			}
			request.Headers.Accept.Add(new MediaTypeWithQualityHeaderValue(CustomMediaTypeNames.UnrealCompactBinary));
			request.Headers.Accept.Add(new MediaTypeWithQualityHeaderValue("application/problem+json"));
			request.Content = content?.Invoke();
			scope.SetAttribute("request_bytes", request.Content?.Headers.ContentLength ?? 0);
			using HttpResponseMessage response = await client.SendAsync(request, HttpCompletionOption.ResponseHeadersRead, token);
			scope.SetAttribute("http_status", (int)response.StatusCode);
			byte[] bytes = await response.Content.ReadAsByteArrayAsync(token);
			scope.SetAttribute("response_bytes", bytes.Length);
			token.ThrowIfCancellationRequested();
			if (response.StatusCode != expectedStatus)
			{
				ProblemDetails? problem = ReadProblem(response, bytes);
				if ((method == HttpMethod.Get || operation == "refresh") && response.StatusCode == HttpStatusCode.NotFound && problem?.Type == "record_not_found")
				{
					scope.SetAttribute("outcome", "missing");
					return default!;
				}
				if (response.StatusCode == HttpStatusCode.ServiceUnavailable && problem?.Type == "incomplete_state")
				{
					throw new PartitionStateIncompleteException(_type, keyspace, prefix);
				}
				if (response.StatusCode == HttpStatusCode.ServiceUnavailable && problem?.Type == "admission_overload")
				{
					throw new PartitionAdmissionException("The remote DataStore table cannot admit the operation.");
				}
				throw new RemoteServiceException($"Remote DataStore {operation} returned HTTP {(int)response.StatusCode} ({problem?.Type ?? response.ReasonPhrase}).",
					new HttpRequestException("Unexpected remote DataStore status.", null, response.StatusCode));
			}
			TResult result = read(response, bytes);
			token.ThrowIfCancellationRequested();
			scope.SetAttribute("outcome", "success");
			return result;
		}
		catch (OperationCanceledException exception) when (!cancellationToken.IsCancellationRequested)
		{
			scope.SetAttribute("outcome", "timeout");
			throw new RemoteServiceException("Remote DataStore request timed out.", exception);
		}
		catch (OperationCanceledException)
		{
			scope.SetAttribute("outcome", "cancelled");
			throw;
		}
		catch (Exception exception) when (exception is HttpRequestException or IOException or InvalidDataException or JsonException or CbException or ArgumentException or OverflowException or IndexOutOfRangeException)
		{
			scope.SetAttribute("outcome", "error");
			throw new RemoteServiceException("Remote DataStore request or response failed.", exception);
		}
	}

	private static HttpContent Content<TModel>(TModel model)
	{
		ByteArrayContent content = new ByteArrayContent(CbSerializer.Serialize(model).GetView().ToArray());
		content.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompactBinary);
		return content;
	}

	private static TModel ReadModel<TModel>(HttpResponseMessage response, byte[] bytes) where TModel : class
	{
		string? mediaType = response.Content.Headers.ContentType?.MediaType;
		if (string.Equals(mediaType, CustomMediaTypeNames.UnrealCompactBinary, StringComparison.OrdinalIgnoreCase))
		{
			CbObject obj = new CbObject(bytes);
			if (typeof(TModel) == typeof(DataStoreRecordResponse) && (!obj["isFinalized"].IsBool() || !obj["serializedLength"].IsInteger()))
			{
				throw new InvalidDataException("Missing native record storage metadata.");
			}
			if (typeof(TModel) == typeof(DataStoreMergeResponse))
			{
				ValidateMergeResults(obj);
			}
			return CbSerializer.Deserialize<TModel>(obj);
		}
		throw new InvalidDataException($"Unsupported remote DataStore response media type '{mediaType ?? "<missing>"}'.");
	}

	private static void ValidateMergeResults(CbObject obj)
	{
		CbField changed = CbField.Empty;
		CbField inserted = CbField.Empty;
		foreach (CbField field in obj)
		{
			if (field.Memory.IsEmpty || !field.HasName())
			{
				throw new InvalidDataException("Invalid remote merge result field.");
			}
			if (field.Name.Span.SequenceEqual("changed"u8))
			{
				if (changed.HasValue())
				{
					throw new InvalidDataException("Duplicate remote merge results.");
				}
				changed = field;
			}
			else if (field.Name.Span.SequenceEqual("inserted"u8))
			{
				if (inserted.HasValue())
				{
					throw new InvalidDataException("Duplicate remote merge insertion results.");
				}
				inserted = field;
			}
		}
		ValidateMergeResultArray(changed);
		if (inserted.HasValue() && !inserted.IsNull())
		{
			ValidateMergeResultArray(inserted);
		}
	}

	private static void ValidateMergeResultArray(CbField field)
	{
		// MergeAsync sends one record. Bound validation before deserializing untrusted arrays.
		if (!field.IsArray() || field.AsArray().Count != 1)
		{
			throw new InvalidDataException("Expected one remote merge result.");
		}
		CbFieldIterator iterator = field.CreateIterator();
		if (!iterator.IsValid() || !iterator.Current.IsBool() || iterator.Current.HasName() || iterator.Current.Memory.IsEmpty)
		{
			throw new InvalidDataException("Invalid remote merge result array.");
		}
		if (iterator.MoveNext())
		{
			throw new InvalidDataException("Expected one remote merge result.");
		}
	}

	private static ProblemDetails? ReadProblem(HttpResponseMessage response, byte[] bytes)
	{
		string? mediaType = response.Content.Headers.ContentType?.MediaType;
		if (string.Equals(mediaType, "application/problem+json", StringComparison.OrdinalIgnoreCase) ||
			string.Equals(mediaType, "application/json", StringComparison.OrdinalIgnoreCase))
		{
			try
			{
				return JsonSerializer.Deserialize<ProblemDetails>(bytes, s_jsonOptions);
			}
			catch (JsonException)
			{
				// An error without a valid ProblemDetails body is still an HTTP failure, never a record miss.
			}
		}
		return null;
	}

	private static DataStoreRecordView ReadRecord(DataStoreRecordResponse record, bool includePayload)
	{
		if (includePayload)
		{
			if (record.Payload is not ReadOnlyMemory<byte> payload || record.Header != null || payload.Length != record.SerializedLength || payload.IsEmpty)
			{
				throw new InvalidDataException("Invalid full native record response.");
			}
			byte[] bytes = payload.ToArray();
			ValidateFullRecord(bytes);
			return DataStoreRecordView.FromPayload(bytes, record.IsFinalized);
		}
		if (record.Header is not ReadOnlyMemory<byte> header || record.Payload != null || header.IsEmpty || record.SerializedLength < header.Length)
		{
			throw new InvalidDataException("Invalid native record projection.");
		}
		if (typeof(T) == typeof(DataStoreRefRecord))
		{
			if (header.Length != DataStoreRefRecord.PayloadHeaderLength)
			{
				throw new InvalidDataException("Invalid Ref header length.");
			}
			DataStoreRefRecord.DeserializeMetadata(header.Span, record.SerializedLength);
		}
		else
		{
			if (header.Length != record.SerializedLength)
			{
				throw new InvalidDataException("Invalid fixed-size native projection.");
			}
			ValidateFullRecord(header.ToArray());
		}
		return DataStoreRecordView.FromMetadata(header, record.SerializedLength, record.IsFinalized);
	}

	private static void ValidateFullRecord(byte[] bytes)
	{
		if (typeof(T) == typeof(DataStoreBlobRecord) && bytes.Length != DataStoreBlobRecord.SerializedLength)
		{
			throw new InvalidDataException("Invalid Blob record length.");
		}
		T.Deserialize(bytes, out T _);
	}

	private static string FormatKey(DataStorePartitionKey key) => Convert.ToHexStringLower(key.ToByteArray());
}
