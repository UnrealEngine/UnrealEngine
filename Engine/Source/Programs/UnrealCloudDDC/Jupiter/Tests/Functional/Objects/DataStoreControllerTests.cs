// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Net.Http.Json;
using System.Security.Claims;
using System.Text;
using System.Text.Encodings.Web;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.AspNet;
using EpicGames.Core;
using EpicGames.Serialization;
using Jupiter.Common;
using Jupiter.Controllers;
using Jupiter.DataStore;
using Jupiter.FunctionalTests.Replication;
using Jupiter.Implementation;
using Jupiter.Tests.Functional;
using Microsoft.AspNetCore.Authentication;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.Hosting.Server.Features;
using Microsoft.AspNetCore.Http;
using Microsoft.AspNetCore.Mvc;
using Microsoft.AspNetCore.TestHost;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using Serilog;
using StackExchange.Redis;

namespace Jupiter.FunctionalTests.Objects;

[TestClass]
[DoNotParallelize]
public class DataStoreControllerTests : FunctionalTestBase
{
	private const string Key = "0123456789abcdef0123456789abcdef01234567";
	private const string BlobHex = "000102030405060708090a0b0c0d0e0f10111213ffffffffffffffff0100000000002000";
	private const string CidHex = "000102030405060708090a0b0c0d0e0f10111213d2040000";
	private readonly List<string> _roots = new List<string>();
	private readonly List<HttpClient> _clients = new List<HttpClient>();
	private readonly InMemoryDataStoreObjectStore _objects = new InMemoryDataStoreObjectStore();
	private readonly Mock<IReferenceResolver> _resolver = new Mock<IReferenceResolver>();
	private IHost? _host;
	private HttpClient? _client;

	[TestInitialize]
	public async Task SetupAsync()
	{
		_resolver.Setup(r => r.ResolveReferencesAsync(It.IsAny<NamespaceId>(), It.IsAny<CbObject>(), It.IsAny<CancellationToken>())).Returns(EmptyReferencesAsync());
		(_host, _client) = await StartAsync();
	}

	[TestCleanup]
	public async Task CleanupAsync()
	{
		foreach (HttpClient client in _clients)
		{
			client.Dispose();
		}
		try
		{
			await CleanupHostsAsync();
		}
		finally
		{
			foreach (string root in _roots)
			{
				if (Directory.Exists(root))
				{
					Directory.Delete(root, true);
				}
			}
		}
	}

	[TestMethod]
	[DataRow("blob", BlobHex, "application/json")]
	[DataRow("blob", BlobHex, "application/x-ue-cb")]
	[DataRow("cid", CidHex, "application/json")]
	[DataRow("cid", CidHex, "application/x-ue-cb")]
	public async Task PointOperationsUseLocalTableAsync(string table, string hex, string mediaType)
	{
		byte[] payload = Convert.FromHexString(hex);
		string path = PathFor(table);
		using HttpResponseMessage put = await SendModelAsync(HttpMethod.Put, path, new DataStorePutRequest { Payload = payload, IsFinalized = true }, mediaType);
		Assert.AreEqual(HttpStatusCode.NoContent, put.StatusCode, await put.Content.ReadAsStringAsync());
		foreach (bool includePayload in new[] { true, false })
		{
			using HttpRequestMessage get = Request(HttpMethod.Get, path + "?consistentRead=true&includePayload=" + includePayload, mediaType);
			using HttpResponseMessage response = await _client!.SendAsync(get);
			Assert.AreEqual(HttpStatusCode.OK, response.StatusCode, await response.Content.ReadAsStringAsync());
			Assert.IsTrue(response.Headers.CacheControl!.NoStore);
			DataStoreRecordResponse record = await ReadAsync<DataStoreRecordResponse>(response, mediaType);
			Assert.IsTrue(record.IsFinalized);
			Assert.AreEqual(payload.Length, record.SerializedLength);
			Assert.AreEqual(includePayload, record.Payload.HasValue);
			Assert.AreEqual(!includePayload, record.Header.HasValue);
			CollectionAssert.AreEqual(payload, (includePayload ? record.Payload!.Value : record.Header!.Value).ToArray());
		}
		using HttpResponseMessage refresh = await _client!.PostAsync(new Uri(path + "/refresh", UriKind.Relative), null);
		Assert.AreEqual(HttpStatusCode.NoContent, refresh.StatusCode);
		using HttpResponseMessage delete = await _client.DeleteAsync(new Uri(path, UriKind.Relative));
		if (table == "cid")
		{
			await AssertProblemAsync(delete, HttpStatusCode.BadRequest, "unsupported_operation");
			CollectionAssert.AreEqual(payload, (await Local<DataStoreCidRecord>().FindAsync(new KeyspaceId("default"), "ab", NativeKey())).Payload);
			return;
		}
		Assert.AreEqual(HttpStatusCode.NoContent, delete.StatusCode);
		using HttpResponseMessage missing = await _client.GetAsync(new Uri(path, UriKind.Relative));
		await AssertProblemAsync(missing, HttpStatusCode.NotFound, "record_not_found");
		using HttpResponseMessage absentDelete = await _client.DeleteAsync(new Uri(path, UriKind.Relative));
		Assert.AreEqual(HttpStatusCode.NoContent, absentDelete.StatusCode);
	}

	[TestMethod]
	public async Task NativeRefDeleteProducesAnImportableTombstoneAsync()
	{
		DataStoreRefRecord.Deserialize(RefPayload(), out DataStoreRefRecord live);
		live.Metadata = live.Metadata with { MutationId = new CbObjectId(1, 0, 0) };
		KeyspaceId keyspace = new KeyspaceId("default");
		await Local<DataStoreRefRecord>().InsertAsync(keyspace, "ab", NativeKey(), live, true, default);
		await Local<DataStoreRefRecord>().InsertAsync(keyspace, "replica", NativeKey(), live, true, default);
		using HttpResponseMessage deleted = await _client!.DeleteAsync(new Uri(PathFor("ref"), UriKind.Relative));
		Assert.AreEqual(HttpStatusCode.NoContent, deleted.StatusCode);
		IDataStoreTableLog log = _host!.Services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(keyspace, TableType.Ref, "ab");
		await log.FlushAsync();
		(DataStoreSegmentId _, DataStorePartitionKey key, byte[] payload) = await log.GetEntriesAsync().LastAsync();
		Assert.AreEqual(NativeKey(), key);
		Assert.IsTrue(payload.Length > 0);
		DataStoreRefRecord.Deserialize(payload, out DataStoreRefRecord tombstone);
		Assert.IsTrue(tombstone.Metadata.IsDeleted);
		Assert.AreNotEqual(live.Metadata.MutationId, tombstone.Metadata.MutationId);
		using HttpResponseMessage imported = await SendModelAsync(HttpMethod.Post, MergePath("ref", "replica"), new DataStoreMergeRequest
		{
			Records = new[] { new DataStoreMergeEntry { Key = Key, Payload = payload } },
		});
		Assert.AreEqual(HttpStatusCode.OK, imported.StatusCode, await imported.Content.ReadAsStringAsync());
		CollectionAssert.AreEqual(new[] { true }, (await ReadAsync<DataStoreMergeResponse>(imported, "application/json")).Changed);
		Assert.AreEqual(DataStoreMergeOutcome.NoOp, await Local<DataStoreRefRecord>().MergeAsync(keyspace, "replica", NativeKey(), live, default));
		using HttpResponseMessage missing = await _client.GetAsync(new Uri(PathFor("ref", "replica"), UriKind.Relative));
		await AssertProblemAsync(missing, HttpStatusCode.NotFound, "record_not_found");
	}

	[TestMethod]
	public async Task MissingCidDeleteDoesNotCreateALogAsync()
	{
		using HttpResponseMessage response = await _client!.DeleteAsync(new Uri(PathFor("cid"), UriKind.Relative));
		await AssertProblemAsync(response, HttpStatusCode.BadRequest, "unsupported_operation");
		Assert.IsFalse(_host!.Services.GetRequiredService<IDataStoreTableLogService>().GetAllLogs().Any(log => log.Type == TableType.Cid));
	}

	[TestMethod]
	[DataRow("application/json")]
	[DataRow("application/x-ue-cb")]
	public async Task RefMetadataProjectionAndCallbacksAsync(string mediaType)
	{
		byte[] payload = RefPayload();
		using HttpResponseMessage put = await SendModelAsync(HttpMethod.Put, PathFor("ref"), new DataStorePutRequest { Payload = payload, IsFinalized = true }, mediaType);
		Assert.AreEqual(HttpStatusCode.NoContent, put.StatusCode, await put.Content.ReadAsStringAsync());
		_resolver.Verify(r => r.ResolveReferencesAsync(It.IsAny<NamespaceId>(), It.IsAny<CbObject>(), It.IsAny<CancellationToken>()), Times.Once);
		using HttpRequestMessage request = Request(HttpMethod.Get, PathFor("ref") + "?includePayload=false", mediaType);
		using HttpResponseMessage response = await _client!.SendAsync(request);
		DataStoreRecordResponse record = await ReadAsync<DataStoreRecordResponse>(response, mediaType);
		Assert.IsNull(record.Payload);
		Assert.AreEqual(payload.Length, record.SerializedLength);
		Assert.IsTrue(record.IsFinalized);
		CollectionAssert.AreEqual(payload.AsMemory(0, 24).ToArray(), record.Header!.Value.ToArray());
		DataStoreRecordView local = await Local<DataStoreRefRecord>().FindAsync(new KeyspaceId("default"), "ab", NativeKey());
		local.AsObject(out DataStoreRefRecord native);
		DataStoreRefRecord.Deserialize(payload, out DataStoreRefRecord expected);
		Assert.AreEqual(expected.Metadata, native.Metadata);
	}

	[TestMethod]
	[DataRow("ref", "application/json")]
	[DataRow("ref", "application/x-ue-cb")]
	[DataRow("cid", "application/json")]
	[DataRow("cid", "application/x-ue-cb")]
	public async Task MergePreservesOrderAndCanReplayAsync(string table, string mediaType)
	{
		byte[] payload = table == "ref" ? RefPayload() : Convert.FromHexString(CidHex);
		byte[] conflicting;
		if (table == "ref")
		{
			DataStoreRefRecord.Deserialize(payload, out DataStoreRefRecord winner);
			winner.Metadata = winner.Metadata with { MutationId = new CbObjectId(2, 0, 0) };
			payload = DataStoreRefRecord.Serialize(winner);
			DataStoreRefRecord.Deserialize(RefPayload("older"), out DataStoreRefRecord older);
			older.Metadata = older.Metadata with { MutationId = new CbObjectId(1, 0, 0) };
			conflicting = DataStoreRefRecord.Serialize(older);
		}
		else
		{
			conflicting = payload.ToArray();
			conflicting[0] ^= 1;
		}
		DataStoreMergeRequest batch = new DataStoreMergeRequest
		{
			Records = new[] { new DataStoreMergeEntry { Key = Key, Payload = payload }, new DataStoreMergeEntry { Key = Key, Payload = conflicting } },
		};
		using HttpResponseMessage response = await SendModelAsync(HttpMethod.Post, MergePath(table), batch, mediaType);
		Assert.AreEqual(HttpStatusCode.OK, response.StatusCode, await response.Content.ReadAsStringAsync());
		DataStoreMergeResponse result = await ReadAsync<DataStoreMergeResponse>(response, mediaType);
		CollectionAssert.AreEqual(new[] { true, false }, result.Changed);
		using HttpResponseMessage replay = await SendModelAsync(HttpMethod.Post, MergePath(table), batch, mediaType);
		DataStoreMergeResponse replayed = await ReadAsync<DataStoreMergeResponse>(replay, mediaType);
		CollectionAssert.AreEqual(new[] { false, false }, replayed.Changed);
		DataStoreRecordView stored = table == "ref"
			? await Local<DataStoreRefRecord>().FindAsync(new KeyspaceId("default"), "ab", NativeKey())
			: await Local<DataStoreCidRecord>().FindAsync(new KeyspaceId("default"), "ab", NativeKey());
		CollectionAssert.AreEqual(payload, stored.Payload);
		_resolver.Verify(r => r.ResolveReferencesAsync(It.IsAny<NamespaceId>(), It.IsAny<CbObject>(), It.IsAny<CancellationToken>()), Times.Never);
	}

	[TestMethod]
	[DataRow("application/json")]
	[DataRow("application/x-ue-cb")]
	public async Task TombstonesAndLegacyRecordsUseNativeReadersAsync(string mediaType)
	{
		DataStoreRefRecord.Deserialize(RefPayload(), out DataStoreRefRecord live);
		live.Metadata = DataStoreMergeMetadata.CreateMutation(DateTime.UtcNow.AddMinutes(-1), isFinalized: true);
		await Local<DataStoreRefRecord>().InsertAsync(new KeyspaceId("default"), "ab", NativeKey(), live, true, default);
		Assert.IsTrue((await Local<DataStoreRefRecord>().FindAsync(new KeyspaceId("default"), "ab", NativeKey())).Found);
		DataStoreRefRecord tombstone = new DataStoreRefRecord { Blob = Array.Empty<byte>(), Metadata = DataStoreMergeMetadata.CreateMutation(DateTime.UtcNow, isDeleted: true) };
		foreach (byte[] payload in new[] { DataStoreRefRecord.Serialize(tombstone), Array.Empty<byte>() })
		{
			using HttpResponseMessage response = await SendModelAsync(HttpMethod.Post, MergePath("ref"), new DataStoreMergeRequest
			{
				Records = new[] { new DataStoreMergeEntry { Key = Key, Payload = payload } },
			}, mediaType);
			Assert.AreEqual(HttpStatusCode.OK, response.StatusCode, await response.Content.ReadAsStringAsync());
		}
		using HttpResponseMessage missing = await _client!.GetAsync(new Uri(PathFor("ref"), UriKind.Relative));
		await AssertProblemAsync(missing, HttpStatusCode.NotFound, "record_not_found");
		byte[] legacy = Convert.FromHexString("6437b3ac38465133ffb63b75273a8db548c5584603000000616263");
		using HttpResponseMessage imported = await SendModelAsync(HttpMethod.Post, MergePath("ref", "legacy"), new DataStoreMergeRequest
		{
			Records = new[] { new DataStoreMergeEntry { Key = Key, Payload = legacy } },
		}, mediaType);
		Assert.AreEqual(HttpStatusCode.OK, imported.StatusCode, await imported.Content.ReadAsStringAsync());
	}

	[TestMethod]
	public async Task InvalidBatchDoesNotCommitEarlierEntriesAsync()
	{
		DataStoreMergeRequest batch = new DataStoreMergeRequest
		{
			Records = new[]
			{
				new DataStoreMergeEntry { Key = Key, Payload = Convert.FromHexString(CidHex) },
				new DataStoreMergeEntry { Key = Key, Payload = new byte[] { 1 } },
			},
		};
		using HttpResponseMessage response = await SendModelAsync(HttpMethod.Post, MergePath("cid"), batch);
		await AssertProblemAsync(response, HttpStatusCode.BadRequest, "invalid_payload");
		Assert.IsFalse((await Local<DataStoreCidRecord>().FindAsync(new KeyspaceId("default"), "ab", NativeKey())).Found);
	}

	[TestMethod]
	[DataRow("application/json", false, false)]
	[DataRow("application/json", false, true)]
	[DataRow("application/json", true, false)]
	[DataRow("application/json", true, true)]
	[DataRow("application/x-ue-cb", false, false)]
	[DataRow("application/x-ue-cb", false, true)]
	[DataRow("application/x-ue-cb", true, false)]
	[DataRow("application/x-ue-cb", true, true)]
	public async Task NativeRefRecordSizeLimitAsync(string mediaType, bool merge, bool oversized)
	{
		byte[] payload = RefPayloadOfSize(FilesystemDataStoreTableLog.MaxObjectSize + (oversized ? 1 : 0));
		using HttpResponseMessage response = merge
			? await SendModelAsync(HttpMethod.Post, MergePath("ref"), new DataStoreMergeRequest
			{
				Records = new[] { new DataStoreMergeEntry { Key = Key, Payload = payload } },
			}, mediaType)
			: await SendModelAsync(HttpMethod.Put, PathFor("ref"), new DataStorePutRequest { Payload = payload, IsFinalized = true }, mediaType);
		if (oversized)
		{
			await AssertProblemAsync(response, HttpStatusCode.BadRequest, "invalid_payload");
			Assert.IsFalse((await Local<DataStoreRefRecord>().FindAsync(new KeyspaceId("default"), "ab", NativeKey())).Found);
			_resolver.Verify(r => r.ResolveReferencesAsync(It.IsAny<NamespaceId>(), It.IsAny<CbObject>(), It.IsAny<CancellationToken>()), Times.Never);
		}
		else
		{
			Assert.AreEqual(merge ? HttpStatusCode.OK : HttpStatusCode.NoContent, response.StatusCode, await response.Content.ReadAsStringAsync());
			CollectionAssert.AreEqual(payload, (await Local<DataStoreRefRecord>().FindAsync(new KeyspaceId("default"), "ab", NativeKey())).Payload);
		}
	}

	[TestMethod]
	[DataRow("application/json")]
	[DataRow("application/x-ue-cb")]
	public async Task OversizedBatchRecordDoesNotCommitEarlierEntriesAsync(string mediaType)
	{
		const string SecondKey = "1123456789abcdef0123456789abcdef01234567";
		DataStoreMergeRequest batch = new DataStoreMergeRequest
		{
			Records = new[]
			{
				new DataStoreMergeEntry { Key = Key, Payload = RefPayload() },
				new DataStoreMergeEntry { Key = SecondKey, Payload = RefPayloadOfSize(FilesystemDataStoreTableLog.MaxObjectSize + 1) },
			},
		};
		using HttpResponseMessage response = await SendModelAsync(HttpMethod.Post, MergePath("ref"), batch, mediaType);
		await AssertProblemAsync(response, HttpStatusCode.BadRequest, "invalid_payload");
		Assert.IsFalse((await Local<DataStoreRefRecord>().FindAsync(new KeyspaceId("default"), "ab", NativeKey())).Found);
		Assert.IsFalse((await Local<DataStoreRefRecord>().FindAsync(new KeyspaceId("default"), "ab", new DataStorePartitionKey(Convert.FromHexString(SecondKey)))).Found);
	}

	[TestMethod]
	[DataRow("application/json")]
	[DataRow("application/x-ue-cb")]
	public async Task InconsistentInlineHashIsPreservedByMergeAndOrdinaryPutAsync(string mediaType)
	{
		byte[] payload = RefPayload();
		payload[0] ^= 1;
		using HttpResponseMessage merge = await SendModelAsync(HttpMethod.Post, MergePath("ref"), new DataStoreMergeRequest
		{
			Records = new[] { new DataStoreMergeEntry { Key = Key, Payload = payload } },
		}, mediaType);
		Assert.AreEqual(HttpStatusCode.OK, merge.StatusCode, await merge.Content.ReadAsStringAsync());
		CollectionAssert.AreEqual(payload, (await Local<DataStoreRefRecord>().FindAsync(new KeyspaceId("default"), "ab", NativeKey(), refresh: false)).Payload);
		_resolver.Verify(r => r.ResolveReferencesAsync(It.IsAny<NamespaceId>(), It.IsAny<CbObject>(), It.IsAny<CancellationToken>()), Times.Never);
		const string PutPrefix = "fresh-put";
		Assert.IsFalse((await Local<DataStoreRefRecord>().FindAsync(new KeyspaceId("default"), PutPrefix, NativeKey(), refresh: false)).Found);
		using HttpResponseMessage put = await SendModelAsync(HttpMethod.Put, PathFor("ref", PutPrefix), new DataStorePutRequest { Payload = payload, IsFinalized = true }, mediaType);
		Assert.AreEqual(HttpStatusCode.NoContent, put.StatusCode, await put.Content.ReadAsStringAsync());
		CollectionAssert.AreEqual(payload, (await Local<DataStoreRefRecord>().FindAsync(new KeyspaceId("default"), PutPrefix, NativeKey(), refresh: false)).Payload);
		_resolver.Verify(r => r.ResolveReferencesAsync(It.IsAny<NamespaceId>(), It.IsAny<CbObject>(), It.IsAny<CancellationToken>()), Times.Once);
	}

	[TestMethod]
	[DataRow("unknown/default/ab/" + Key, HttpStatusCode.NotFound)]
	[DataRow("ImportReceipt/default/ab/" + Key, HttpStatusCode.NotFound)]
	[DataRow("blob/default/ab/invalid", HttpStatusCode.BadRequest)]
	[DataRow("blob/.pool/ab/" + Key, HttpStatusCode.BadRequest)]
	[DataRow("blob/pool./ab/" + Key, HttpStatusCode.BadRequest)]
	[DataRow("blob/default/a%5Cb/" + Key, HttpStatusCode.BadRequest)]
	[DataRow("blob/default/ab/" + Key + "?consistentRead=invalid", HttpStatusCode.BadRequest)]
	public async Task InvalidRoutesAndQueriesAreErrorsAsync(string suffix, HttpStatusCode expected)
	{
		using HttpResponseMessage response = await _client!.GetAsync(new Uri("/api/v2/datastore/" + suffix, UriKind.Relative));
		Assert.AreEqual(expected, response.StatusCode);
	}

	[TestMethod]
	[DataRow("{}")]
	[DataRow("null")]
	[DataRow("{\"payload\":null,\"isFinalized\":true}")]
	[DataRow("{\"payload\":\"!!!!\",\"isFinalized\":true}")]
	[DataRow("{\"payload\":\"\",\"isFinalized\":true")]
	public async Task MalformedJsonCannotDeleteARecordAsync(string json)
	{
		byte[] original = RefPayload();
		DataStoreRefRecord.Deserialize(original, out DataStoreRefRecord record);
		await Local<DataStoreRefRecord>().InsertAsync(new KeyspaceId("default"), "ab", NativeKey(), record, true, default);
		using HttpRequestMessage request = Request(HttpMethod.Put, PathFor("ref"));
		request.Content = new StringContent(json, Encoding.UTF8, "application/json");
		using HttpResponseMessage response = await _client!.SendAsync(request);
		Assert.AreEqual(HttpStatusCode.BadRequest, response.StatusCode);
		CollectionAssert.AreEqual(original, (await Local<DataStoreRefRecord>().FindAsync(new KeyspaceId("default"), "ab", NativeKey())).Payload);
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task CompactBinaryPutRequiresBooleanFinalizationAsync(int shape)
	{
		byte[] original = RefPayload();
		DataStoreRefRecord.Deserialize(original, out DataStoreRefRecord record);
		await Local<DataStoreRefRecord>().InsertAsync(new KeyspaceId("default"), "ab", NativeKey(), record, true, default);
		CbWriter writer = new CbWriter();
		writer.BeginObject();
		writer.WriteBinary("payload", original);
		if (shape == 1)
		{
			writer.WriteString("isFinalized", "true");
		}
		else if (shape == 2)
		{
			writer.WriteInteger("isFinalized", 1);
		}
		else if (shape == 3)
		{
			writer.WriteNull("isFinalized");
		}
		writer.EndObject();
		using HttpRequestMessage request = Request(HttpMethod.Put, PathFor("ref"));
		request.Content = new ByteArrayContent(writer.ToByteArray());
		request.Content.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompactBinary);
		using HttpResponseMessage response = await _client!.SendAsync(request);
		Assert.AreEqual(HttpStatusCode.BadRequest, response.StatusCode, await response.Content.ReadAsStringAsync());
		DataStoreRecordView stored = await Local<DataStoreRefRecord>().FindAsync(new KeyspaceId("default"), "ab", NativeKey());
		Assert.IsTrue(stored.IsFinalized);
		CollectionAssert.AreEqual(original, stored.Payload);
	}

	[TestMethod]
	[DataRow("0200")]
	[DataRow("02ff")]
	[DataRow("0000")]
	public async Task MalformedCompactBinaryCannotSucceedOrBecomeAMissAsync(string hex)
	{
		using HttpRequestMessage request = Request(HttpMethod.Put, PathFor("ref"));
		request.Content = new ByteArrayContent(Convert.FromHexString(hex));
		request.Content.Headers.ContentType = new MediaTypeHeaderValue("application/x-ue-cb");
		using HttpResponseMessage response = await _client!.SendAsync(request);
		await AssertProblemAsync(response, HttpStatusCode.BadRequest, "invalid_request");
	}

	[TestMethod]
	[DataRow(false, "application/json")]
	[DataRow(false, "application/x-ue-cb")]
	[DataRow(true, "application/json")]
	[DataRow(true, "application/x-ue-cb")]
	public async Task DeniedWritesDoNotReadTheBodyAsync(bool merge, string mediaType)
	{
		AuthSettings auth = _host!.Services.GetRequiredService<IOptionsMonitor<AuthSettings>>().CurrentValue;
		auth.Enabled = true;
		auth.Acls.Clear();
		auth.Acls.Add(new AclEntry { Claims = new List<string> { "*" }, Actions = new List<JupiterAclAction> { JupiterAclAction.ReadDataStore } });
		await using UnreadableRequestStream body = new UnreadableRequestStream();
		HttpContext response = await _host.GetTestServer().SendAsync(context =>
		{
			context.Request.Method = merge ? "POST" : "PUT";
			context.Request.Path = merge ? MergePath("cid") : PathFor("cid");
			context.Request.ContentType = mediaType;
			context.Request.ContentLength = 1024;
			context.Request.Body = body;
		});
		Assert.AreEqual(StatusCodes.Status403Forbidden, response.Response.StatusCode);
		Assert.AreEqual(0, body.Reads);
	}

	[TestMethod]
	public async Task AuthenticationAndGlobalPermissionsAreRequiredAsync()
	{
		using HttpRequestMessage anonymous = Request(HttpMethod.Get, PathFor("blob"));
		anonymous.Headers.Add("X-Test-Anonymous", "true");
		using HttpResponseMessage unauthorized = await _client!.SendAsync(anonymous);
		Assert.AreEqual(HttpStatusCode.Unauthorized, unauthorized.StatusCode);
		AuthSettings auth = _host!.Services.GetRequiredService<IOptionsMonitor<AuthSettings>>().CurrentValue;
		auth.Enabled = true;
		auth.Acls.Clear();
		using HttpResponseMessage forbidden = await _client.GetAsync(new Uri(PathFor("blob"), UriKind.Relative));
		Assert.AreEqual(HttpStatusCode.Forbidden, forbidden.StatusCode);
	}

	[TestMethod]
	[DataRow("objects", false, false)]
	[DataRow("read", true, false)]
	[DataRow("write", false, true)]
	[DataRow("read-write", true, true)]
	public async Task DataStorePermissionsAreIndependentOfObjectPermissionsAsync(string grant, bool canRead, bool canWrite)
	{
		AuthSettings auth = _host!.Services.GetRequiredService<IOptionsMonitor<AuthSettings>>().CurrentValue;
		auth.Enabled = true;
		auth.Acls.Clear();
		List<JupiterAclAction> actions = grant switch
		{
			"objects" => new List<JupiterAclAction> { JupiterAclAction.ReadObject, JupiterAclAction.WriteObject, JupiterAclAction.DeleteObject },
			"read" => new List<JupiterAclAction> { JupiterAclAction.ReadDataStore },
			"write" => new List<JupiterAclAction> { JupiterAclAction.WriteDataStore },
			_ => new List<JupiterAclAction> { JupiterAclAction.ReadDataStore, JupiterAclAction.WriteDataStore },
		};
		auth.Acls.Add(new AclEntry { Claims = new List<string> { "*" }, Actions = actions });
		using HttpResponseMessage read = await _client!.GetAsync(new Uri(PathFor("blob"), UriKind.Relative));
		Assert.AreEqual(canRead ? HttpStatusCode.NotFound : HttpStatusCode.Forbidden, read.StatusCode);
		using HttpResponseMessage put = await SendModelAsync(HttpMethod.Put, PathFor("blob"), new DataStorePutRequest { Payload = Convert.FromHexString(BlobHex), IsFinalized = true });
		Assert.AreEqual(canWrite ? HttpStatusCode.NoContent : HttpStatusCode.Forbidden, put.StatusCode);
		using HttpResponseMessage refresh = await _client.PostAsync(new Uri(PathFor("blob") + "/refresh", UriKind.Relative), null);
		Assert.AreEqual(canWrite ? HttpStatusCode.NoContent : HttpStatusCode.Forbidden, refresh.StatusCode);
		using HttpResponseMessage delete = await _client.DeleteAsync(new Uri(PathFor("blob"), UriKind.Relative));
		Assert.AreEqual(canWrite ? HttpStatusCode.NoContent : HttpStatusCode.Forbidden, delete.StatusCode);
		using HttpResponseMessage merge = await SendModelAsync(HttpMethod.Post, MergePath("cid"), new DataStoreMergeRequest
		{
			Records = new[] { new DataStoreMergeEntry { Key = Key, Payload = Convert.FromHexString(CidHex) } },
		});
		Assert.AreEqual(canWrite ? HttpStatusCode.OK : HttpStatusCode.Forbidden, merge.StatusCode);
	}

	[TestMethod]
	[DataRow("DataStore:Enabled", "false", "blob")]
	[DataRow("DataStore:RefMergeWritesEnabled", "false", "ref")]
	[DataRow("DataStore:RemoteTables:0", "Blob", "blob")]
	public async Task UnavailableTablesAreErrorsAsync(string name, string value, string table)
	{
		(IHost _, HttpClient client) = await StartAsync(new Dictionary<string, string?> { [name] = value });
		using HttpResponseMessage response = await client.GetAsync(new Uri(PathFor(table), UriKind.Relative));
		await AssertProblemAsync(response, HttpStatusCode.ServiceUnavailable, "table_unavailable");
	}

	[TestMethod]
	public async Task NativeWritesReportAdmissionPressureAsync()
	{
		(IHost host, HttpClient client) = await StartAsync(new Dictionary<string, string?> { ["DataStore:BlockPartitions:PendingEntries"] = "1" });
		using HttpResponseMessage warm = await client.GetAsync(new Uri(PathFor("ref"), UriKind.Relative));
		await AssertProblemAsync(warm, HttpStatusCode.NotFound, "record_not_found");
		using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(10));
		using BlockMaintenanceBudget.Lease held = await host.Services.GetRequiredService<BlockMaintenanceService>().Budget.ReserveAsync(1, timeout.Token);
		using HttpRequestMessage firstRequest = Request(HttpMethod.Put, PathFor("ref"));
		firstRequest.Content = JsonContent.Create(new DataStorePutRequest { Payload = RefPayload(), IsFinalized = true });
		using HttpResponseMessage first = await client.SendAsync(firstRequest);
		Assert.AreEqual(HttpStatusCode.NoContent, first.StatusCode, await first.Content.ReadAsStringAsync());
		const string SecondKey = "abcdef0123456789abcdef0123456789abcdef01";
		Uri secondPath = new Uri("/api/v2/datastore/ref/default/ab/" + SecondKey, UriKind.Relative);
		using HttpRequestMessage secondRequest = Request(HttpMethod.Put, secondPath.ToString());
		secondRequest.Content = JsonContent.Create(new DataStorePutRequest { Payload = RefPayload(), IsFinalized = true });
		using HttpResponseMessage rejected = await client.SendAsync(secondRequest);
		await AssertProblemAsync(rejected, HttpStatusCode.ServiceUnavailable, "admission_overload");
		using HttpResponseMessage missing = await client.GetAsync(secondPath);
		await AssertProblemAsync(missing, HttpStatusCode.NotFound, "record_not_found");
	}

	[TestMethod]
	[DataRow("get", true, false)]
	[DataRow("get", true, true)]
	[DataRow("put", false, false)]
	[DataRow("put", false, true)]
	[DataRow("delete", false, false)]
	[DataRow("delete", false, true)]
	[DataRow("refresh", false, false)]
	[DataRow("refresh", false, true)]
	[DataRow("refresh", true, false)]
	[DataRow("refresh", true, true)]
	[DataRow("merge", false, false)]
	[DataRow("merge", false, true)]
	[DataRow("merge", true, false)]
	[DataRow("merge", true, true)]
	public async Task RedisFailuresReturnStructuredDependencyErrorsAsync(string operation, bool failRead, bool timeout)
	{
		byte[] payload = RefPayload();
		(DataStoreSegmentId, DataStorePartitionKey, byte[])[] entries = operation == "refresh"
			? new[] { (new DataStoreSegmentId(0, 1, 1, 1), new DataStorePartitionKey(Convert.FromHexString(Key)), payload) }
			: Array.Empty<(DataStoreSegmentId, DataStorePartitionKey, byte[])>();
		Exception failure = timeout
			? new RedisTimeoutException("Injected Redis timeout.", CommandStatus.Sent)
			: new RedisConnectionException(ConnectionFailureType.UnableToConnect, "Injected Redis failure.");
		Mock<IDataStoreTableLog> log = new Mock<IDataStoreTableLog>();
		log.Setup(l => l.GetEntriesAsync(It.IsAny<DataStoreSegmentId?>(), It.IsAny<Action<DataStoreSegmentId, Exception>?>(), It.IsAny<CancellationToken>()))
			.Returns(entries.ToAsyncEnumerable());
		log.SetupGet(l => l.ReadRecentValueSupported).Returns(failRead);
		log.Setup(l => l.ReadRecentValueAsync(It.IsAny<DataStorePartitionKey>())).ThrowsAsync(failure);
		log.Setup(l => l.InsertAsync(It.IsAny<DataStorePartitionKey>(), It.IsAny<byte[]>(), It.IsAny<CancellationToken>())).ThrowsAsync(failure);
		(DataStoreController controller, IDataStoreTable<DataStoreRefRecord> _) = ControlledController<DataStoreRefRecord>(TableType.Ref, log);
		await using MemoryStream? body = operation switch
		{
			"put" => SetRequestBody(controller, new DataStorePutRequest { Payload = payload, IsFinalized = true }),
			"merge" => SetRequestBody(controller, new DataStoreMergeRequest { Records = new[] { new DataStoreMergeEntry { Key = Key, Payload = payload } } }),
			_ => null,
		};
		IActionResult result = operation switch
		{
			"get" => await controller.GetAsync("ref", "default", "ab", Key, new DataStoreReadOptions { ConsistentRead = true }, default),
			"put" => await controller.PutAsync("ref", "default", "ab", Key, default),
			"delete" => await controller.DeleteAsync("ref", "default", "ab", Key, default),
			"refresh" => await controller.RefreshAsync("ref", "default", "ab", Key, default),
			"merge" => await controller.MergeAsync("ref", "default", "ab", default),
			_ => throw new AssertFailedException("Unexpected operation."),
		};
		ObjectResult unavailable = (ObjectResult)result;
		Assert.AreEqual(503, unavailable.StatusCode);
		Assert.AreEqual("dependency_failure", ((ProblemDetails)unavailable.Value!).Type);
		log.Verify(l => l.ReadRecentValueAsync(It.IsAny<DataStorePartitionKey>()), failRead ? Times.Once() : Times.Never());
		log.Verify(l => l.InsertAsync(It.IsAny<DataStorePartitionKey>(), It.IsAny<byte[]>(), It.IsAny<CancellationToken>()), failRead ? Times.Never() : Times.Once());
	}

	[TestMethod]
	public async Task IncompletePartitionIsNotReportedAsAMissAsync()
	{
		(DataStoreController controller, IDataStoreTable<DataStoreCidRecord> _) = ControlledController((_, _, _) => Task.CompletedTask, skipSegment: true);
		ObjectResult result = (ObjectResult)await controller.GetAsync("cid", "default", "ab", Key, new DataStoreReadOptions { ThrowOnIncompleteState = true }, default);
		Assert.AreEqual(503, result.StatusCode);
		Assert.AreEqual("incomplete_state", ((ProblemDetails)result.Value!).Type);
		ObjectResult missing = (ObjectResult)await controller.GetAsync("cid", "default", "ab", Key, new DataStoreReadOptions(), default);
		Assert.AreEqual(404, missing.StatusCode);
		Assert.AreEqual("record_not_found", ((ProblemDetails)missing.Value!).Type);
		await using MemoryStream body = SetRequestBody(controller, new DataStoreMergeRequest
		{
			Records = new[] { new DataStoreMergeEntry { Key = Key, Payload = Convert.FromHexString(CidHex) } },
		});
		ObjectResult merge = (ObjectResult)await controller.MergeAsync("cid", "default", "ab", default);
		Assert.AreEqual(503, merge.StatusCode);
		Assert.AreEqual("incomplete_state", ((ProblemDetails)merge.Value!).Type);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task ExplicitRefreshReportsMissingRecordsOnlyInCompletePartitionsAsync(bool incomplete)
	{
		int appends = 0;
		(DataStoreController controller, IDataStoreTable<DataStoreCidRecord> _) = ControlledController((_, _, _) =>
		{
			appends++;
			return Task.CompletedTask;
		}, skipSegment: incomplete);
		IActionResult result = await controller.RefreshAsync("cid", "default", "ab", Key, default);
		if (incomplete)
		{
			ObjectResult unavailable = (ObjectResult)result;
			Assert.AreEqual(503, unavailable.StatusCode);
			Assert.AreEqual("incomplete_state", ((ProblemDetails)unavailable.Value!).Type);
		}
		else
		{
			ObjectResult missing = (ObjectResult)result;
			Assert.AreEqual(404, missing.StatusCode);
			Assert.AreEqual("record_not_found", ((ProblemDetails)missing.Value!).Type);
		}
		Assert.AreEqual(0, appends);
	}

	[TestMethod]
	public async Task CancellationReachesTheLocalLogAsync()
	{
		TaskCompletionSource entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		CancellationToken observed = default;
		(DataStoreController controller, IDataStoreTable<DataStoreCidRecord> _) = ControlledController(async (_, _, token) =>
		{
			observed = token;
			entered.TrySetResult();
			await release.Task.WaitAsync(token);
		});
		using CancellationTokenSource cancellation = new CancellationTokenSource();
		await using MemoryStream body = SetRequestBody(controller, new DataStorePutRequest { Payload = Convert.FromHexString(CidHex), IsFinalized = true });
		Task<IActionResult> pending = controller.PutAsync("cid", "default", "ab", Key, cancellation.Token);
		try
		{
			await entered.Task.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.AreEqual(cancellation.Token, observed);
			Assert.IsFalse(pending.IsCompleted);
			await cancellation.CancelAsync();
			await Assert.ThrowsAsync<OperationCanceledException>(async () => await pending.WaitAsync(TimeSpan.FromSeconds(10)));
		}
		finally
		{
			release.TrySetCanceled();
		}
	}

	[TestMethod]
	public async Task PartialMergeFailureCanReplayTheWholeBatchAsync()
	{
		int appends = 0;
		bool fail = true;
		(DataStoreController controller, IDataStoreTable<DataStoreCidRecord> table) = ControlledController((_, _, _) =>
		{
			appends++;
			return fail && appends == 2 ? Task.FromException(new RemoteServiceException("Injected append failure.")) : Task.CompletedTask;
		});
		const string SecondKey = "abcdef0123456789abcdef0123456789abcdef01";
		DataStoreMergeRequest batch = new DataStoreMergeRequest
		{
			Records = new[]
			{
				new DataStoreMergeEntry { Key = Key, Payload = Convert.FromHexString(CidHex) },
				new DataStoreMergeEntry { Key = SecondKey, Payload = Convert.FromHexString(CidHex) },
			},
		};
		await using MemoryStream body = SetRequestBody(controller, batch);
		ObjectResult failure = (ObjectResult)await controller.MergeAsync("cid", "default", "ab", default);
		Assert.AreEqual(503, failure.StatusCode);
		Assert.AreEqual(2, appends);
		Assert.IsTrue((await table.FindAsync(new KeyspaceId("default"), "ab", NativeKey())).Found);
		Assert.IsFalse((await table.FindAsync(new KeyspaceId("default"), "ab", new DataStorePartitionKey(Convert.FromHexString(SecondKey)))).Found);
		fail = false;
		body.Position = 0;
		OkObjectResult replay = (OkObjectResult)await controller.MergeAsync("cid", "default", "ab", default);
		CollectionAssert.AreEqual(new[] { false, true }, ((DataStoreMergeResponse)replay.Value!).Changed);
		Assert.AreEqual(3, appends);
	}

	[TestMethod]
	public async Task KestrelUsesActualInternalPortAsync()
	{
		(IHost host, HttpClient client) = await StartAsync(realServer: true);
		JupiterSettings settings = host.Services.GetRequiredService<IOptionsMonitor<JupiterSettings>>().CurrentValue;
		settings.InternalApiPorts = new List<int> { client.BaseAddress!.Port };
		using HttpResponseMessage read = await client.GetAsync(new Uri(PathFor("blob"), UriKind.Relative));
		await AssertProblemAsync(read, HttpStatusCode.NotFound, "record_not_found");
		settings.InternalApiPorts = new List<int> { 1 };
		using HttpResponseMessage external = await client.GetAsync(new Uri(PathFor("blob"), UriKind.Relative));
		Assert.AreEqual(HttpStatusCode.NotFound, external.StatusCode);
		Assert.IsFalse((await external.Content.ReadAsStringAsync()).Contains("record_not_found", StringComparison.Ordinal));
	}

	[TestMethod]
	public async Task NativeWritesBypassKestrelBodyLimitAsync()
	{
		(IHost host, HttpClient client) = await StartAsync(realServer: true, maxRequestBodySize: 32);
		host.Services.GetRequiredService<IOptionsMonitor<JupiterSettings>>().CurrentValue.InternalApiPorts = new List<int> { client.BaseAddress!.Port };
		byte[] payload = RefPayload();
		using HttpRequestMessage put = Request(HttpMethod.Put, PathFor("ref"));
		put.Content = new ByteArrayContent(CbSerializer.Serialize(new DataStorePutRequest { Payload = payload, IsFinalized = true }).GetView().ToArray());
		put.Content.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompactBinary);
		using HttpResponseMessage inserted = await client.SendAsync(put);
		Assert.AreEqual(HttpStatusCode.NoContent, inserted.StatusCode, await inserted.Content.ReadAsStringAsync());
		using HttpRequestMessage merge = Request(HttpMethod.Post, MergePath("ref"));
		merge.Content = new ByteArrayContent(CbSerializer.Serialize(new DataStoreMergeRequest
		{
			Records = new[] { new DataStoreMergeEntry { Key = Key, Payload = payload } },
		}).GetView().ToArray());
		merge.Content.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompactBinary);
		using HttpResponseMessage merged = await client.SendAsync(merge);
		Assert.AreEqual(HttpStatusCode.OK, merged.StatusCode, await merged.Content.ReadAsStringAsync());
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task StaleRefDependencyTimeoutReturnsUnavailableAsync(int engine)
	{
		DataStoreRefRecord.Deserialize(RefPayload(), out DataStoreRefRecord record);
		record.Metadata = DataStoreMergeMetadata.CreateMutation(DateTime.UtcNow.AddDays(-8), isFinalized: true);
		DataStoreSegmentId segment = new DataStoreSegmentId(0, (uint)(DateTimeOffset.UtcNow.AddDays(-8).ToUnixTimeSeconds() - 1_609_459_200), 0, 1);
		_objects.Seed($"Objects/Ref/default/stale/{segment}.bulk", DataStoreSegmentTestData.CreateRecordSegmentBytes(NativeKey(), DataStoreRefRecord.Serialize(record)));
		(IHost _, HttpClient client) = await StartAsync(new Dictionary<string, string?>
		{
			["DataStore:CompactPartitionsEnabled"] = (engine != 0).ToString(),
			["DataStore:BlockPartitions:Enabled"] = (engine >= 2).ToString(),
			["DataStore:BlockPartitions:PayloadPaging:Enabled"] = (engine == 3).ToString(),
			["DataStore:BackgroundReadRefreshEnabled"] = "false",
		});
		_resolver.Setup(r => r.ResolveReferencesAsync(It.IsAny<NamespaceId>(), It.IsAny<CbObject>(), It.IsAny<CancellationToken>())).Returns(FailedReferencesAsync(timeout: true));
		using HttpResponseMessage response = await client.GetAsync(new Uri(PathFor("ref", "stale"), UriKind.Relative));
		await AssertProblemAsync(response, HttpStatusCode.ServiceUnavailable, "dependency_failure");
		_resolver.Verify(r => r.ResolveReferencesAsync(It.IsAny<NamespaceId>(), It.IsAny<CbObject>(), It.IsAny<CancellationToken>()), Times.Once);
		_resolver.Setup(r => r.ResolveReferencesAsync(It.IsAny<NamespaceId>(), It.IsAny<CbObject>(), It.IsAny<CancellationToken>())).Returns(EmptyReferencesAsync());
		using HttpResponseMessage retry = await client.GetAsync(new Uri(PathFor("ref", "stale"), UriKind.Relative));
		Assert.AreEqual(HttpStatusCode.OK, retry.StatusCode, await retry.Content.ReadAsStringAsync());
	}

	[TestMethod]
	public async Task DependencyFailureIsNotReportedAsSuccessOrMissingAsync()
	{
		_resolver.Setup(r => r.ResolveReferencesAsync(It.IsAny<NamespaceId>(), It.IsAny<CbObject>(), It.IsAny<CancellationToken>())).Returns(FailedReferencesAsync());
		using HttpResponseMessage response = await SendModelAsync(HttpMethod.Put, PathFor("ref"), new DataStorePutRequest { Payload = RefPayload(), IsFinalized = true });
		await AssertProblemAsync(response, HttpStatusCode.ServiceUnavailable, "dependency_failure");
	}

	[TestMethod]
	public async Task PutWaitsForRequiredDependencyWorkAsync()
	{
		TaskCompletionSource entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		_resolver.Setup(r => r.ResolveReferencesAsync(It.IsAny<NamespaceId>(), It.IsAny<CbObject>(), It.IsAny<CancellationToken>())).Returns(DelayedReferencesAsync(entered, release.Task));
		Task<HttpResponseMessage> pending = SendModelAsync(HttpMethod.Put, PathFor("ref"), new DataStorePutRequest { Payload = RefPayload(), IsFinalized = true });
		try
		{
			await entered.Task.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.IsFalse(pending.IsCompleted);
		}
		finally
		{
			release.TrySetResult();
		}
		using HttpResponseMessage response = await pending;
		Assert.AreEqual(HttpStatusCode.NoContent, response.StatusCode);
	}

	[TestMethod]
	public async Task BlobRejectsMergeAndUnsupportedMediaAsync()
	{
		using HttpResponseMessage merge = await SendModelAsync(HttpMethod.Post, MergePath("blob"), new DataStoreMergeRequest
		{
			Records = new[] { new DataStoreMergeEntry { Key = Key, Payload = Convert.FromHexString(BlobHex) } },
		});
		await AssertProblemAsync(merge, HttpStatusCode.BadRequest, "unsupported_operation");
		using HttpRequestMessage unsupported = Request(HttpMethod.Put, PathFor("blob"));
		unsupported.Content = new StringContent("unsupported", Encoding.UTF8, "application/xml");
		using HttpResponseMessage response = await _client!.SendAsync(unsupported);
		Assert.AreEqual(HttpStatusCode.UnsupportedMediaType, response.StatusCode);
	}

	private static MemoryStream SetRequestBody<T>(DataStoreController controller, T model)
	{
		MemoryStream stream = new MemoryStream(CbSerializer.Serialize(model).GetView().ToArray());
		controller.Request.ContentType = CustomMediaTypeNames.UnrealCompactBinary;
		controller.Request.Body = stream;
		return stream;
	}

	private static async IAsyncEnumerable<ReferenceResolutionItem> FailedReferencesAsync(bool timeout = false)
	{
		await Task.FromException(timeout ? new TaskCanceledException("Injected dependency timeout.") : new RemoteServiceException("Injected dependency failure."));
		yield break;
	}

	private static async IAsyncEnumerable<ReferenceResolutionItem> DelayedReferencesAsync(TaskCompletionSource entered, Task release)
	{
		entered.TrySetResult();
		await release;
		yield break;
	}

	private IDataStoreTable<T> Local<T>() where T : struct, IDataStoreTableObject<T> => _host!.Services.GetRequiredService<IDataStoreTableService>().GetLocalTableByType<T>();
	private static DataStorePartitionKey NativeKey() => new DataStorePartitionKey(Convert.FromHexString(Key));
	private static string PathFor(string table, string prefix = "ab") => $"/api/v2/datastore/{table}/default/{prefix}/{Key}";
	private static string MergePath(string table, string prefix = "ab") => $"/api/v2/datastore/{table}/default/{prefix}/merge";

	private static byte[] RefPayload(string value = "abc")
	{
		CbWriter writer = new CbWriter();
		writer.BeginObject();
		writer.WriteString("value", value);
		writer.EndObject();
		byte[] inline = writer.ToByteArray();
		DataStoreRefRecord record = new DataStoreRefRecord(BlobId.FromIoHash(IoHash.Compute(inline)), inline)
		{
			Metadata = DataStoreMergeMetadata.CreateMutation(DateTime.UtcNow, isFinalized: true),
		};
		return DataStoreRefRecord.Serialize(record);
	}

	private static byte[] RefPayloadOfSize(int serializedLength)
	{
		int overhead = RefPayload(new string('x', serializedLength)).Length - serializedLength;
		byte[] payload = RefPayload(new string('x', serializedLength - overhead));
		Assert.AreEqual(serializedLength, payload.Length);
		return payload;
	}

	private static HttpRequestMessage Request(HttpMethod method, string path, string mediaType = "application/json")
	{
		HttpRequestMessage request = new HttpRequestMessage(method, path);
		request.Headers.Accept.Add(new MediaTypeWithQualityHeaderValue(mediaType));
		request.Headers.Accept.Add(new MediaTypeWithQualityHeaderValue("application/problem+json"));
		return request;
	}

	private async Task<HttpResponseMessage> SendModelAsync<T>(HttpMethod method, string path, T model, string mediaType = "application/json")
	{
		using HttpRequestMessage request = Request(method, path, mediaType);
		request.Content = mediaType == "application/json" ? JsonContent.Create(model) : new ByteArrayContent(CbSerializer.Serialize(model).GetView().ToArray());
		request.Content.Headers.ContentType = new MediaTypeHeaderValue(mediaType);
		return await _client!.SendAsync(request);
	}

	private static async Task<T> ReadAsync<T>(HttpResponseMessage response, string mediaType) where T : class => mediaType == "application/json"
		? (await response.Content.ReadFromJsonAsync<T>())!
		: CbSerializer.Deserialize<T>(await response.Content.ReadAsByteArrayAsync());

	private static async Task AssertProblemAsync(HttpResponseMessage response, HttpStatusCode status, string type)
	{
		Assert.AreEqual(status, response.StatusCode, await response.Content.ReadAsStringAsync());
		ProblemDetails? problem = await response.Content.ReadFromJsonAsync<ProblemDetails>();
		Assert.IsNotNull(problem);
		Assert.AreEqual((int)status, problem.Status);
		Assert.AreEqual(type, problem.Type);
	}

	private async Task<(IHost Host, HttpClient Client)> StartAsync(Dictionary<string, string?>? overrides = null, bool realServer = false, long? maxRequestBodySize = null)
	{
		string root = Path.Combine(Path.GetTempPath(), "jupiter-native-api-" + Guid.NewGuid().ToString("N"));
		_roots.Add(root);
		Dictionary<string, string?> settings = new Dictionary<string, string?>
		{
			["UnrealCloudDDC:ReferencesDbImplementation"] = "Memory",
			["UnrealCloudDDC:ContentIdStoreImplementation"] = "Memory",
			["UnrealCloudDDC:BlobIndexImplementation"] = "Memory",
			["UnrealCloudDDC:ReplicationLogWriterImplementation"] = "Memory",
			["UnrealCloudDDC:StorageImplementations:0"] = "Memory",
			["UnrealCloudDDC:EventImplementation"] = "Local",
			["UnrealCloudDDC:DataStoreImplementation"] = "Filesystem",
			["DataStore:Enabled"] = "true", ["DataStore:RootDir"] = root,
			["DataStore:RefMergeWritesEnabled"] = "true",
			["DataStore:RemoteEndpoint"] = "http://datastore/",
			["DataStore:BlockPartitions:Enabled"] = "true",
			["DataStore:BlockPartitions:PayloadPaging:Enabled"] = "true",
			["DataStore:BlockPartitions:PayloadPaging:RootDir"] = Path.Combine(root, "payloads"),
			["DataStore:RebuildCron"] = "0 0 30 2 *",
			["Kestrel:Endpoints:Http:Url"] = "http://127.0.0.1:0",
			["Kestrel:Endpoints:Http2:Url"] = "http://127.0.0.1:0",
			["Kestrel:Endpoints:Http2:Protocols"] = "Http1",
			["PayloadBuffering:FilesystemTempPayloadRoot"] = Path.Combine(root, "temp"),
			["Redis:Enabled"] = "false", ["CacheRef:Enabled"] = "false",
			["S3:BucketName"] = "tests-native-api", ["S3:SiteBucketsPerStoragePool:default:test"] = "tests-native-api",
		};
		if (overrides != null)
		{
			foreach (KeyValuePair<string, string?> pair in overrides)
			{
				settings[pair.Key] = pair.Value;
			}
		}
		IConfiguration configuration = new ConfigurationBuilder().AddJsonFile("appsettings.Testing.json").AddInMemoryCollection(settings).Build();
		Serilog.Core.Logger logger = new LoggerConfiguration().ReadFrom.Configuration(configuration).CreateLogger();
		IHost host = TrackHost(new HostBuilder().ConfigureWebHost(web =>
		{
			if (realServer)
			{
				web.UseKestrel(options => options.Limits.MaxRequestBodySize = maxRequestBodySize ?? 30_000_000);
			}
			else
			{
				web.UseTestServer();
			}
			web
			.UseConfiguration(configuration).UseEnvironment("Testing")
			.ConfigureServices(services => services.AddSerilog(logger, dispose: true))
			.UseStartup<JupiterStartup>().ConfigureTestServices(services =>
			{
				services.AddSingleton<IDataStoreObjectStore>(_objects);
				services.AddSingleton(_resolver.Object);
				services.AddHttpClient("DataStore").ConfigurePrimaryHttpMessageHandler(() => new UnexpectedRemoteHandler());
				services.AddAuthentication(options =>
				{
					options.DefaultAuthenticateScheme = "datastore-test";
					options.DefaultChallengeScheme = "datastore-test";
				}).AddScheme<AuthenticationSchemeOptions, DataStoreTestAuthenticationHandler>("datastore-test", _ => { });
			});
		}).Build());
		await host.StartAsync();
		HttpClient client = realServer
			? new HttpClient { BaseAddress = new Uri(host.Services.GetRequiredService<Microsoft.AspNetCore.Hosting.Server.IServer>().Features.Get<IServerAddressesFeature>()!.Addresses.First()) }
			: host.GetTestClient();
		_clients.Add(client);
		return (host, client);
	}

	private static async IAsyncEnumerable<ReferenceResolutionItem> EmptyReferencesAsync()
	{
		await Task.CompletedTask;
		yield break;
	}

	private sealed class UnreadableRequestStream : MemoryStream
	{
		public int Reads { get; private set; }
		public override int Read(byte[] buffer, int offset, int count)
		{
			Reads++;
			throw new AssertFailedException("An unauthorized request body was read.");
		}
		public override Task<int> ReadAsync(byte[] buffer, int offset, int count, CancellationToken cancellationToken)
		{
			Reads++;
			throw new AssertFailedException("An unauthorized request body was read.");
		}
		public override ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default)
		{
			Reads++;
			throw new AssertFailedException("An unauthorized request body was read.");
		}
		public override Task CopyToAsync(Stream destination, int bufferSize, CancellationToken cancellationToken)
		{
			Reads++;
			throw new AssertFailedException("An unauthorized request body was read.");
		}
	}

	private sealed class UnexpectedRemoteHandler : HttpMessageHandler
	{
		protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
			=> throw new AssertFailedException("Native endpoints must not forward to remote tables.");
	}

	private (DataStoreController Controller, IDataStoreTable<DataStoreCidRecord> Table) ControlledController(Func<DataStorePartitionKey, byte[], CancellationToken, Task> append, bool skipSegment = false)
	{
		Mock<IDataStoreTableLog> log = new Mock<IDataStoreTableLog>();
		log.Setup(l => l.GetEntriesAsync(It.IsAny<DataStoreSegmentId?>(), It.IsAny<Action<DataStoreSegmentId, Exception>?>(), It.IsAny<CancellationToken>()))
			.Callback<DataStoreSegmentId?, Action<DataStoreSegmentId, Exception>?, CancellationToken>((_, skipped, _) =>
			{
				if (skipSegment)
				{
					skipped?.Invoke(default, new InvalidDataException("Injected skipped segment."));
				}
			})
			.Returns(Enumerable.Empty<(DataStoreSegmentId, DataStorePartitionKey, byte[])>().ToAsyncEnumerable());
		log.Setup(l => l.InsertAsync(It.IsAny<DataStorePartitionKey>(), It.IsAny<byte[]>(), It.IsAny<CancellationToken>())).Returns(append);
		return ControlledController<DataStoreCidRecord>(TableType.Cid, log);
	}

	private (DataStoreController Controller, IDataStoreTable<T> Table) ControlledController<T>(TableType type, Mock<IDataStoreTableLog> log) where T : struct, IDataStoreTableObject<T>
	{
		Mock<IDataStoreTableLogService> logs = new Mock<IDataStoreTableLogService>();
		logs.Setup(l => l.GetLogFor(It.IsAny<KeyspaceId>(), It.IsAny<TableType>(), It.IsAny<string>())).Returns(log.Object);
		DataStoreTable<T> table = new DataStoreTable<T>(new LogOverrideServices(_host!.Services, logs.Object), type);
		Mock<IDataStoreTableService> tables = new Mock<IDataStoreTableService>();
		tables.Setup(t => t.IsLocal(type)).Returns(true);
		tables.Setup(t => t.GetLocalTableByType<T>()).Returns(table);
		Mock<IRequestHelper> access = new Mock<IRequestHelper>();
		access.Setup(a => a.HasAccessForGlobalOperationsAsync(It.IsAny<ClaimsPrincipal>(), It.IsAny<JupiterAclAction[]>())).ReturnsAsync((ActionResult?)null);
		DataStoreController controller = new DataStoreController(tables.Object, access.Object,
			_host.Services.GetRequiredService<IOptionsMonitor<DataStoreSettings>>(), _host.Services.GetRequiredService<ILogger<DataStoreController>>())
		{
			ControllerContext = new ControllerContext { HttpContext = new Microsoft.AspNetCore.Http.DefaultHttpContext { RequestServices = _host.Services } },
		};
		return (controller, table);
	}

	private sealed class LogOverrideServices : IServiceProvider
	{
		private readonly IServiceProvider _services;
		private readonly IDataStoreTableLogService _logs;

		public LogOverrideServices(IServiceProvider services, IDataStoreTableLogService logs)
		{
			_services = services;
			_logs = logs;
		}

		public object? GetService(Type serviceType) => serviceType == typeof(IDataStoreTableLogService) ? _logs : _services.GetService(serviceType);
	}
}

public sealed class DataStoreTestAuthenticationHandler : AuthenticationHandler<AuthenticationSchemeOptions>
{
	public DataStoreTestAuthenticationHandler(IOptionsMonitor<AuthenticationSchemeOptions> options, ILoggerFactory logger, UrlEncoder encoder) : base(options, logger, encoder) { }

	protected override Task<AuthenticateResult> HandleAuthenticateAsync()
	{
		if (Request.Headers.ContainsKey("X-Test-Anonymous"))
		{
			return Task.FromResult(AuthenticateResult.NoResult());
		}
		ClaimsPrincipal principal = new ClaimsPrincipal(new ClaimsIdentity(new[] { new Claim(ClaimTypes.Name, "native-worker") }, Scheme.Name));
		return Task.FromResult(AuthenticateResult.Success(new AuthenticationTicket(principal, Scheme.Name)));
	}
}
