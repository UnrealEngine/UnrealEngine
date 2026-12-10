// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Security.Claims;
using System.Text.Encodings.Web;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Serialization;
using Jupiter.Common;
using Jupiter.DataStore;
using Jupiter.FunctionalTests.Replication;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Jupiter.Tests.Functional;
using Microsoft.AspNetCore.Authentication;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.Hosting.Server;
using Microsoft.AspNetCore.Hosting.Server.Features;
using Microsoft.AspNetCore.Http;
using Microsoft.AspNetCore.TestHost;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using Serilog;

namespace Jupiter.FunctionalTests.Objects;

[TestClass]
[DoNotParallelize]
public class RemoteDataStoreTests : FunctionalTestBase
{
	private static readonly NamespaceId s_namespace = new NamespaceId("remote-tests");
	private static readonly BucketId s_bucket = new BucketId("bucket");
	private static readonly RefId s_ref = RefId.FromName("record");
	private static readonly TableType[] s_remoteTables = { TableType.Ref, TableType.Blob, TableType.Cid };
	private readonly List<string> _roots = new List<string>();
	private readonly Credentials _credentials = new Credentials();
	private readonly ConcurrentQueue<string> _requests = new ConcurrentQueue<string>();
	private readonly ResolverCounter _apiResolver = new ResolverCounter();
	private readonly ResolverCounter _workerResolver = new ResolverCounter();
	private IHost? _api;
	private IHost? _worker;
	private Func<HttpRequestMessage, HttpResponseMessage, CancellationToken, Task>? _afterResponse;
	private readonly DefaultHttpContext _workerPolicyContext = new DefaultHttpContext();

	[TestMethod]
	public async Task ForcedRemoteWritesPropagatePolicyToRequiredCallbacksAsync()
	{
		await StartPairAsync(s_remoteTables);
		byte[] attachment = new byte[] { 17, 18 };
		BlobId attachmentHash = BlobId.FromBlob(attachment);
		await _api!.Services.GetRequiredService<IBlobService>().PutObjectAsync(s_namespace, attachment, attachmentHash);
		_workerPolicyContext.Request.Headers[CommonHeaders.ForceDataStore] = "true";
		_afterResponse = (request, response, _) =>
		{
			Assert.AreEqual("true", request.Headers.GetValues(CommonHeaders.ForceDataStore).Single());
			return Task.CompletedTask;
		};
		IReferencesStore refs = _worker!.Services.GetRequiredService<IReferencesStore>();
		CbObject payload = CbObject.Build(writer => writer.WriteBinaryAttachment("attachment", attachmentHash.AsIoHash()));
		byte[] bytes = payload.GetView().ToArray();
		BlobId hash = BlobId.FromBlob(bytes);
		await refs.PutAsync(s_namespace, s_bucket, s_ref, hash, bytes, false);
		Assert.IsTrue(_apiResolver.Calls > 0);
		Assert.AreEqual(_apiResolver.Calls, _apiResolver.ForcedCalls);
		Assert.IsFalse((await refs.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None))!.IsFinalized);
		await refs.FinalizeAsync(s_namespace, s_bucket, s_ref, hash);
		Assert.IsTrue((await refs.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None))!.IsFinalized);
		await refs.DeleteAsync(s_namespace, s_bucket, s_ref);
		Assert.IsNull(await refs.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None));
		Assert.AreEqual(_apiResolver.Calls, _apiResolver.ForcedCalls);
	}

	[TestMethod]
	public async Task ForcedRemoteOperationsAllowMissingAcknowledgementAsync()
	{
		await StartPairAsync(s_remoteTables);
		_workerPolicyContext.Request.Headers[CommonHeaders.ForceDataStore] = "true";
		_afterResponse = (request, response, _) =>
		{
			Assert.AreEqual("true", request.Headers.GetValues(CommonHeaders.ForceDataStore).Single());
			Assert.IsFalse(response.Headers.Contains("X-Jupiter-DataStore"));
			return Task.CompletedTask;
		};
		IBlobIndex blobs = _worker!.Services.GetRequiredService<IBlobIndex>();
		BlobId blob = BlobId.FromBlob(new byte[] { 1 });
		_credentials.Token = "write";
		await blobs.AddBlobToIndexAsync(s_namespace, blob, 1);
		_credentials.Token = "read";
		Assert.IsTrue(await blobs.BlobExistsInRegionAsync(s_namespace, blob));
		_credentials.Token = "write";
		await blobs.RemoveBlobFromAllRegionsAsync(s_namespace, blob);
		_credentials.Token = "read";
		Assert.IsFalse(await blobs.BlobExistsInRegionAsync(s_namespace, blob));
		CollectionAssert.AreEqual(new[] { "PUT", "GET", "DELETE", "GET" }, _requests.Select(path => path.Split(' ')[0]).ToArray());
	}

	[TestCleanup]
	public async Task CleanupAsync()
	{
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
	[DataRow(false)]
	[DataRow(true)]
	public async Task StoreWrappersWorkAcrossWorkerAndApiAsync(bool kestrel)
	{
		await StartPairAsync(s_remoteTables, kestrel);
		IServiceProvider worker = _worker!.Services;
		IBlobIndex blobs = worker.GetRequiredService<IBlobIndex>();
		byte[] blobBytes = new byte[] { 1, 2, 3 };
		BlobId blob = BlobId.FromBlob(blobBytes);
		Assert.IsFalse(await blobs.BlobExistsInRegionAsync(s_namespace, blob));
		await worker.GetRequiredService<IBlobService>().PutObjectAsync(s_namespace, blobBytes, blob);
		Assert.IsTrue(await blobs.BlobExistsInRegionAsync(s_namespace, blob));
		IContentIdStore cids = worker.GetRequiredService<IContentIdStore>();
		ContentId cid = new ContentId("abcdef0123456789abcdef0123456789abcdef01");
		await cids.PutAsync(s_namespace, cid, new[] { blob }, 3, 12);
		ContentIdMapping mapping = await cids.GetContentIdMappingsAsync(s_namespace, cid).SingleAsync();
		Assert.AreEqual(3, mapping.Weight);
		CollectionAssert.AreEqual(new[] { blob }, await worker.GetRequiredService<IContentIdResolver>().ResolveAsync(s_namespace, cid, mustBeContentId: true));
		Assert.IsTrue(_requests.Any(path => path.Contains("/cid/shared-pool/ab/", StringComparison.Ordinal)));

		IReferencesStore refs = worker.GetRequiredService<IReferencesStore>();
		byte[] payload = CbObject.Empty.GetView().ToArray();
		BlobId hash = BlobId.FromBlob(payload);
		await refs.PutAsync(s_namespace, s_bucket, s_ref, hash, payload, false);
		Assert.AreEqual(1, _apiResolver.Calls);
		Assert.AreEqual(0, _workerResolver.Calls);
		RefRecord? metadata = await refs.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.None, IReferencesStore.OperationFlags.ThrowOnIncompleteState);
		Assert.IsNotNull(metadata);
		Assert.IsFalse(metadata.IsFinalized);
		Assert.IsNull(metadata.InlinePayload);
		Assert.AreEqual(hash, metadata.BlobIdentifier);
		IDataStoreTable<DataStoreRefRecord> remoteRefs = worker.GetRequiredService<IDataStoreTableService>().GetTableByType<DataStoreRefRecord>();
		KeyspaceId keyspace = KeyspaceId.FromNamespace(s_namespace);
		DataStorePartitionKey key = DataStoreRefRecord.GetPartitionKey(s_ref);
		(await remoteRefs.FindAsync(keyspace, s_bucket.ToString(), key)).AsObject(out DataStoreRefRecord before);
		await refs.FinalizeAsync(s_namespace, s_bucket, s_ref, hash);
		(await remoteRefs.FindAsync(keyspace, s_bucket.ToString(), key)).AsObject(out DataStoreRefRecord finalized);
		Assert.AreEqual(before.Metadata with { IsFinalized = true }, finalized.Metadata);
		IDataStoreTableLog refLog = _api!.Services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(keyspace, TableType.Ref, s_bucket.ToString());
		await refLog.FlushAsync();
		int entriesBeforeRepeat = await refLog.GetEntriesAsync().CountAsync();
		int requestsBeforeRepeat = _requests.Count;
		int callbacksBeforeRepeat = _apiResolver.Calls;
		await refs.PutAsync(s_namespace, s_bucket, s_ref, hash, payload, false);
		string[] repeatedRequests = _requests.Skip(requestsBeforeRepeat).ToArray();
		Assert.AreEqual(2, repeatedRequests.Length, "An accepted remote Put needs one admission lookup and one awaited refresh.");
		Assert.IsTrue(repeatedRequests.Last().EndsWith("/refresh", StringComparison.Ordinal));
		Assert.AreEqual(callbacksBeforeRepeat, _apiResolver.Calls, "Fresh equal-content use must not repeat dependency refresh.");
		await refLog.FlushAsync();
		Assert.AreEqual(entriesBeforeRepeat, await refLog.GetEntriesAsync().CountAsync());
		(await remoteRefs.FindAsync(keyspace, s_bucket.ToString(), key)).AsObject(out DataStoreRefRecord repeated);
		Assert.AreEqual(finalized.Metadata, repeated.Metadata);
		CollectionAssert.AreEqual(finalized.Blob, repeated.Blob);
		byte[] different = CbObject.Build(w => w.WriteString("value", "different")).GetView().ToArray();
		await Assert.ThrowsExactlyAsync<RefAlreadyExistsException>(() => refs.PutAsync(s_namespace, s_bucket, s_ref, BlobId.FromBlob(different), different, true));

		IDataStoreTableService apiTables = _api!.Services.GetRequiredService<IDataStoreTableService>();
		IDataStoreTableLog log = _api.Services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(keyspace, TableType.Ref, s_bucket.ToString());
		await log.FlushAsync();
		Assert.IsTrue(await apiTables.DehydratePrefixIfIdleAsync(TableType.Ref, keyspace, s_bucket.ToString(), TimeSpan.Zero, default));
		RefRecord? rehydrated = await refs.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None);
		Assert.IsNotNull(rehydrated);
		Assert.IsTrue(rehydrated.IsFinalized);
		CollectionAssert.AreEqual(payload, rehydrated.InlinePayload);
		await refs.DeleteAsync(s_namespace, s_bucket, s_ref);
		Assert.IsNull(await refs.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None));
		await remoteRefs.InsertAsync(keyspace, "legacy", key, new DataStoreRefRecord(hash, payload), true, default);
		Assert.IsTrue((await remoteRefs.FindAsync(keyspace, "legacy", key)).IsFinalized);
		await remoteRefs.DeleteAsync(keyspace, "legacy", key, default);
		Assert.IsFalse((await remoteRefs.FindAsync(keyspace, "legacy", key)).Found);

		int callbacks = _apiResolver.Calls;
		Assert.AreEqual(DataStoreMergeOutcome.Inserted, await remoteRefs.MergeAsync(keyspace, "imports", key, finalized, default));
		Assert.AreEqual(DataStoreMergeOutcome.NoOp, await remoteRefs.MergeAsync(keyspace, "imports", key, finalized, default));
		Assert.AreEqual(callbacks, _apiResolver.Calls);
		(await remoteRefs.FindAsync(keyspace, "imports", key)).AsObject(out DataStoreRefRecord imported);
		Assert.AreEqual(finalized.Metadata, imported.Metadata);
		await blobs.RemoveBlobFromAllRegionsAsync(s_namespace, blob);
		Assert.IsFalse(await blobs.BlobExistsInRegionAsync(s_namespace, blob));
		await AssertReceiptOnlyWorkerAsync();
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task TypedMergeFinalizesOnlyTheSameMutationLocallyAndRemotelyAsync(bool remote)
	{
		await StartPairAsync(remote ? new[] { TableType.Ref } : Array.Empty<TableType>());
		IDataStoreTable<DataStoreRefRecord> table = _worker!.Services.GetRequiredService<IDataStoreTableService>().GetTableByType<DataStoreRefRecord>();
		KeyspaceId keyspace = KeyspaceId.FromNamespace(s_namespace);
		DataStorePartitionKey key = DataStoreRefRecord.GetPartitionKey(s_ref);
		byte[] payload = CbObject.Empty.GetView().ToArray();
		DataStoreRefRecord legacy = new DataStoreRefRecord(BlobId.FromBlob(payload), payload);
		DataStoreRefRecord native = legacy with { Metadata = DataStoreMergeMetadata.CreateMutation(DateTime.UtcNow) };
		await table.InsertAsync(keyspace, s_bucket.ToString(), key, native, false, default);
		Assert.IsFalse((await table.FindAsync(keyspace, s_bucket.ToString(), key)).IsFinalized);
		int callbacks = _workerResolver.Calls + _apiResolver.Calls;
		Assert.AreEqual(DataStoreMergeOutcome.NoOp, await table.MergeAsync(keyspace, s_bucket.ToString(), key, legacy, default));
		DataStoreRecordView result = await table.FindAsync(keyspace, s_bucket.ToString(), key);
		Assert.IsFalse(result.IsFinalized);
		result.AsObject(out DataStoreRefRecord merged);
		Assert.AreEqual(native.Metadata, merged.Metadata);

		DataStoreRefRecord finalized = native with { Metadata = native.Metadata with { IsFinalized = true } };
		Assert.AreEqual(DataStoreMergeOutcome.Updated, await table.MergeAsync(keyspace, s_bucket.ToString(), key, finalized, default));
		Assert.AreEqual(DataStoreMergeOutcome.NoOp, await table.MergeAsync(keyspace, s_bucket.ToString(), key, native, default));
		Assert.AreEqual(DataStoreMergeOutcome.NoOp, await table.MergeAsync(keyspace, s_bucket.ToString(), key, legacy, default));
		result = await table.FindAsync(keyspace, s_bucket.ToString(), key);
		Assert.IsTrue(result.IsFinalized);
		result.AsObject(out merged);
		Assert.AreEqual(finalized.Metadata, merged.Metadata);
		CollectionAssert.AreEqual(payload, merged.Blob);
		Assert.AreEqual(callbacks, _workerResolver.Calls + _apiResolver.Calls, "Typed imports must not run ordinary-use callbacks.");
	}

	[TestMethod]
	public async Task LocalRefDependenciesUseRemoteCidAndBlobAsync()
	{
		await StartPairAsync(new[] { TableType.Blob, TableType.Cid });
		IServiceProvider worker = _worker!.Services;
		byte[] bytes = new byte[] { 4, 5, 6 };
		BlobId blob = BlobId.FromBlob(bytes);
		ContentId cid = new ContentId("abcdef0123456789abcdef0123456789abcdef01");
		await worker.GetRequiredService<IBlobService>().PutObjectAsync(s_namespace, bytes, blob);
		await worker.GetRequiredService<IContentIdStore>().PutAsync(s_namespace, cid, new[] { blob }, 3, 3);
		_requests.Clear();
		CbObject payload = CbObject.Build(w => w.WriteBinaryAttachment("dependency", cid.AsIoHash()));
		IDataStoreTableService tables = worker.GetRequiredService<IDataStoreTableService>();
		await tables.GetTableByType<DataStoreRefRecord>().InsertAsync(KeyspaceId.FromNamespace(s_namespace), s_bucket.ToString(), DataStoreRefRecord.GetPartitionKey(s_ref),
			new DataStoreRefRecord(BlobId.FromBlob(payload.GetView().ToArray()), payload.GetView().ToArray()), true, default);
		Assert.AreEqual(1, _workerResolver.Calls);
		Assert.AreEqual(0, _apiResolver.Calls);
		Assert.IsTrue(_requests.Any(path => path.StartsWith("GET /api/v2/datastore/cid/", StringComparison.Ordinal)));
		Assert.AreEqual(1, _requests.Count(path => path.StartsWith("POST /api/v2/datastore/blob/", StringComparison.Ordinal) && path.EndsWith("/refresh", StringComparison.Ordinal)));
		Assert.IsFalse(_requests.Any(path => path.Contains("/datastore/ref/", StringComparison.Ordinal)));
		CollectionAssert.AreEquivalent(new[] { TableType.Ref, TableType.ImportReceipt }, tables.GetLocalTableTypes().ToArray());
		Assert.IsTrue(worker.GetRequiredService<IDataStoreTableLogService>().GetAllLogs().All(log => log.Type == TableType.Ref));
	}

	[TestMethod]
	public async Task IdenticalPutInsertsWhenRefDisappearsBetweenRemoteRequestsAsync()
	{
		await StartPairAsync(new[] { TableType.Ref });
		IReferencesStore refs = _worker!.Services.GetRequiredService<IReferencesStore>();
		IDataStoreTable<DataStoreRefRecord> local = _api!.Services.GetRequiredService<IDataStoreTableService>().GetLocalTableByType<DataStoreRefRecord>();
		KeyspaceId keyspace = KeyspaceId.FromNamespace(s_namespace);
		DataStorePartitionKey key = DataStoreRefRecord.GetPartitionKey(s_ref);
		byte[] payload = CbObject.Empty.GetView().ToArray();
		BlobId hash = BlobId.FromBlob(payload);
		await refs.PutAsync(s_namespace, s_bucket, s_ref, hash, payload, true);
		(await local.FindAsync(keyspace, s_bucket.ToString(), key)).AsObject(out DataStoreRefRecord original);
		_afterResponse = async (request, response, token) =>
		{
			if (request.Method == HttpMethod.Get && response.StatusCode == HttpStatusCode.OK)
			{
				await local.DeleteAsync(keyspace, s_bucket.ToString(), key, token);
			}
		};
		try
		{
			await refs.PutAsync(s_namespace, s_bucket, s_ref, hash, payload, true);
		}
		finally
		{
			_afterResponse = null;
		}
		DataStoreRecordView retained = await local.FindAsync(keyspace, s_bucket.ToString(), key);
		Assert.IsTrue(retained.Found);
		retained.AsObject(out DataStoreRefRecord recreated);
		Assert.AreEqual(original.BlobHash, recreated.BlobHash);
		CollectionAssert.AreEqual(payload, recreated.Blob);
		Assert.AreNotEqual(original.Metadata.MutationId, recreated.Metadata.MutationId);
	}

	[TestMethod]
	public async Task ConcurrentRefPutsRetainReadThenWriteSemanticsAsync()
	{
		await StartPairAsync(s_remoteTables);
		IReferencesStore refs = _worker!.Services.GetRequiredService<IReferencesStore>();
		TaskCompletionSource readsFinished = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		int reads = 0;
		_afterResponse = async (request, response, token) =>
		{
			if (request.Method == HttpMethod.Get && response.StatusCode == HttpStatusCode.NotFound)
			{
				if (Interlocked.Increment(ref reads) == 2)
				{
					readsFinished.TrySetResult();
				}
				await readsFinished.Task.WaitAsync(token);
			}
		};
		byte[] first = CbObject.Build(w => w.WriteString("value", "first")).GetView().ToArray();
		byte[] second = CbObject.Build(w => w.WriteString("value", "second")).GetView().ToArray();
		using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(10));
		try
		{
			await Task.WhenAll(refs.PutAsync(s_namespace, s_bucket, s_ref, BlobId.FromBlob(first), first, true, cancellationToken: timeout.Token),
				refs.PutAsync(s_namespace, s_bucket, s_ref, BlobId.FromBlob(second), second, true, cancellationToken: timeout.Token));
		}
		finally
		{
			readsFinished.TrySetResult();
			_afterResponse = null;
		}
		Assert.AreEqual(2, reads);
		RefRecord? stored = await refs.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None);
		Assert.IsNotNull(stored);
		Assert.IsTrue(stored.BlobIdentifier.Equals(BlobId.FromBlob(first)) || stored.BlobIdentifier.Equals(BlobId.FromBlob(second)));
	}

	[TestMethod]
	public async Task RequestsUseDedicatedDataStoreGrantsAsync()
	{
		await StartPairAsync(s_remoteTables);
		IDataStoreTable<DataStoreBlobRecord> table = _worker!.Services.GetRequiredService<IDataStoreTableService>().GetTableByType<DataStoreBlobRecord>();
		DataStorePartitionKey key = new DataStorePartitionKey(new byte[20]);
		KeyspaceId pool = new KeyspaceId("shared-pool");
		_credentials.Token = "read";
		Assert.IsFalse((await table.FindAsync(pool, "ab", key)).Found);
		RemoteServiceException forbidden = await Assert.ThrowsExactlyAsync<RemoteServiceException>(() => table.DeleteAsync(pool, "ab", key, default));
		Assert.AreEqual(HttpStatusCode.Forbidden, ((HttpRequestException)forbidden.InnerException!).StatusCode);
		_credentials.Token = "write";
		await table.DeleteAsync(pool, "ab", key, default);
		RemoteServiceException forbiddenRead = await Assert.ThrowsExactlyAsync<RemoteServiceException>(() => table.FindAsync(pool, "ab", key));
		Assert.AreEqual(HttpStatusCode.Forbidden, ((HttpRequestException)forbiddenRead.InnerException!).StatusCode);
		_credentials.Token = null;
		RemoteServiceException anonymous = await Assert.ThrowsExactlyAsync<RemoteServiceException>(() => table.FindAsync(pool, "ab", key));
		Assert.AreEqual(HttpStatusCode.Unauthorized, ((HttpRequestException)anonymous.InnerException!).StatusCode);
	}

	[TestMethod]
	[DataRow(false, false, null)]
	[DataRow(false, true, null)]
	[DataRow(true, false, null)]
	[DataRow(true, true, null)]
	[DataRow(false, false, "incomplete_state")]
	[DataRow(false, true, "incomplete_state")]
	[DataRow(true, false, "incomplete_state")]
	[DataRow(true, true, "incomplete_state")]
	[DataRow(false, false, "admission_overload")]
	[DataRow(false, true, "admission_overload")]
	[DataRow(true, false, "admission_overload")]
	[DataRow(true, true, "admission_overload")]
	public async Task RemoteCidOutagePreservesRawBlobFallbackAsync(bool mustBeContentId, bool rawExists, string? errorType)
	{
		await StartPairAsync(new[] { TableType.Cid });
		IServiceProvider worker = _worker!.Services;
		byte[] bytes = new byte[] { 4, 5, 6 };
		BlobId raw = BlobId.FromBlob(bytes);
		ContentId cid = ContentId.FromBlobIdentifier(raw);
		if (rawExists)
		{
			await worker.GetRequiredService<IBlobService>().PutObjectAsync(s_namespace, bytes, raw);
		}
		_afterResponse = (request, response, _) =>
		{
			Assert.AreEqual(HttpMethod.Get, request.Method);
			StringAssert.StartsWith(request.RequestUri!.AbsolutePath, "/api/v2/datastore/cid/", StringComparison.Ordinal);
			response.StatusCode = HttpStatusCode.ServiceUnavailable;
			if (errorType != null)
			{
				response.Content.Dispose();
				response.Content = new StringContent($"{{\"type\":\"{errorType}\"}}", System.Text.Encoding.UTF8, "application/problem+json");
			}
			return Task.CompletedTask;
		};
		IContentIdResolver resolver = worker.GetRequiredService<IContentIdResolver>();
		if (!mustBeContentId && rawExists)
		{
			CollectionAssert.AreEqual(new[] { raw }, await resolver.ResolveAsync(s_namespace, cid));
		}
		else
		{
			ContentIdStoreUnavailableException exception = await Assert.ThrowsExactlyAsync<ContentIdStoreUnavailableException>(() => resolver.ResolveAsync(s_namespace, cid, mustBeContentId));
			Type expectedType = errorType switch
			{
				"incomplete_state" => typeof(PartitionStateIncompleteException),
				"admission_overload" => typeof(PartitionAdmissionException),
				_ => typeof(RemoteServiceException),
			};
			Assert.AreEqual(expectedType, exception.InnerException?.GetType());
		}
		Assert.AreEqual(1, _requests.Count(path => path.StartsWith("GET /api/v2/datastore/cid/", StringComparison.Ordinal)));
	}

	[TestMethod]
	[DataRow(false, false, false)]
	[DataRow(false, false, true)]
	[DataRow(false, true, false)]
	[DataRow(false, true, true)]
	[DataRow(true, false, false)]
	[DataRow(true, false, true)]
	[DataRow(true, true, false)]
	[DataRow(true, true, true)]
	public async Task CidReplayMissPreservesIncompleteStateAndRawFallbackAsync(bool incomplete, bool mustBeContentId, bool rawExists)
	{
		await StartPairAsync(new[] { TableType.Cid });
		byte[] bytes = new byte[] { 4, 5, 6 };
		BlobId raw = BlobId.FromBlob(bytes);
		ContentId cid = ContentId.FromBlobIdentifier(raw);
		if (incomplete)
		{
			string root = _api!.Services.GetRequiredService<IOptionsMonitor<DataStoreSettings>>().CurrentValue.RootDir;
			string directory = Path.Combine(root, TableType.Cid.ToString(), "shared-pool", Convert.ToHexStringLower(cid.HashData.AsSpan()[..1]));
			Directory.CreateDirectory(directory);
			// A truncated segment header makes the real filesystem replay mark this partition incomplete.
			await File.WriteAllBytesAsync(Path.Combine(directory, DataStoreSegmentId.NewId() + ".bulk"), new byte[] { 0 });
		}
		if (rawExists)
		{
			await _worker!.Services.GetRequiredService<IBlobService>().PutObjectAsync(s_namespace, bytes, raw);
		}
		_afterResponse = (request, response, _) =>
		{
			Assert.AreEqual(HttpMethod.Get, request.Method);
			StringAssert.StartsWith(request.RequestUri!.AbsolutePath, "/api/v2/datastore/cid/", StringComparison.Ordinal);
			StringAssert.Contains(request.RequestUri.Query, "throwOnIncompleteState=True", StringComparison.Ordinal);
			Assert.AreEqual(incomplete ? HttpStatusCode.ServiceUnavailable : HttpStatusCode.NotFound, response.StatusCode);
			return Task.CompletedTask;
		};
		IContentIdResolver resolver = _worker!.Services.GetRequiredService<IContentIdResolver>();
		if (!mustBeContentId && rawExists)
		{
			CollectionAssert.AreEqual(new[] { raw }, await resolver.ResolveAsync(s_namespace, cid));
		}
		else if (incomplete)
		{
			ContentIdStoreUnavailableException exception = await Assert.ThrowsExactlyAsync<ContentIdStoreUnavailableException>(() => resolver.ResolveAsync(s_namespace, cid, mustBeContentId));
			Assert.IsInstanceOfType<PartitionStateIncompleteException>(exception.InnerException);
		}
		else
		{
			Assert.IsNull(await resolver.ResolveAsync(s_namespace, cid, mustBeContentId));
		}
		Assert.AreEqual(1, _requests.Count);

		IContentIdStore local = _api!.Services.GetRequiredService<IContentIdStore>();
		if (incomplete)
		{
			ContentIdStoreUnavailableException exception = await Assert.ThrowsExactlyAsync<ContentIdStoreUnavailableException>(async () => await local.GetContentIdMappingsAsync(s_namespace, cid).ToArrayAsync());
			Assert.IsInstanceOfType<PartitionStateIncompleteException>(exception.InnerException);
		}
		else
		{
			Assert.AreEqual(0, (await local.GetContentIdMappingsAsync(s_namespace, cid).ToArrayAsync()).Length);
		}
	}

	private async Task AssertReceiptOnlyWorkerAsync()
	{
		IDataStoreTableService tables = _worker!.Services.GetRequiredService<IDataStoreTableService>();
		CollectionAssert.AreEquivalent(new[] { TableType.ImportReceipt }, tables.GetLocalTableTypes().ToArray());
		int requests = _requests.Count;
		DataStoreTable<DataStoreImportReceipt> receipts = tables.GetLocalTableByType<DataStoreImportReceipt>();
		KeyspaceId keyspace = KeyspaceId.FromNamespace(s_namespace);
		DataStorePartitionKey key = new DataStorePartitionKey(new byte[20]);
		await receipts.InsertAsync(keyspace, "receipts", key, new DataStoreImportReceipt(), true, default);
		Assert.IsNotNull(await receipts.ReadWithoutRefreshAsync(keyspace, "receipts", key, default));
		Assert.AreEqual(requests, _requests.Count);
		Assert.IsTrue(_worker.Services.GetRequiredService<IDataStoreTableLogService>().GetAllLogs().All(log => log.Type == TableType.ImportReceipt));
		string root = _worker.Services.GetRequiredService<IOptionsMonitor<DataStoreSettings>>().CurrentValue.RootDir;
		foreach (TableType type in s_remoteTables)
		{
			Assert.IsFalse(tables.IsLocal(type));
			Assert.ThrowsExactly<NotSupportedException>(() => tables.RequireLocal(type));
			Assert.IsFalse(Directory.Exists(Path.Combine(root, type.ToString())));
		}
	}

	private async Task StartPairAsync(TableType[] remote, bool kestrel = false)
	{
		_api = await StartHostAsync(false, Array.Empty<TableType>(), kestrel);
		AuthSettings auth = _api.Services.GetRequiredService<IOptionsMonitor<AuthSettings>>().CurrentValue;
		auth.Enabled = true;
		auth.Acls.Clear();
		auth.Acls.Add(new AclEntry { Claims = new List<string> { "role=read" }, Actions = new List<JupiterAclAction> { JupiterAclAction.ReadDataStore } });
		auth.Acls.Add(new AclEntry { Claims = new List<string> { "role=write" }, Actions = new List<JupiterAclAction> { JupiterAclAction.WriteDataStore } });
		auth.Acls.Add(new AclEntry { Claims = new List<string> { "role=both" }, Actions = new List<JupiterAclAction> { JupiterAclAction.ReadDataStore, JupiterAclAction.WriteDataStore } });
		if (kestrel)
		{
			Uri endpoint = new Uri(_api.Services.GetRequiredService<IServer>().Features.Get<IServerAddressesFeature>()!.Addresses.First());
			_api.Services.GetRequiredService<IOptionsMonitor<JupiterSettings>>().CurrentValue.InternalApiPorts = new List<int> { endpoint.Port };
		}
		_worker = await StartHostAsync(true, remote, kestrel);
	}

	private async Task<IHost> StartHostAsync(bool worker, TableType[] remote, bool kestrel)
	{
		string root = Path.Combine(Path.GetTempPath(), "jupiter-remote-table-" + Guid.NewGuid().ToString("N"));
		_roots.Add(root);
		Dictionary<string, string?> settings = new Dictionary<string, string?>
		{
			["UnrealCloudDDC:ReferencesDbImplementation"] = "DataStore",
			["UnrealCloudDDC:ContentIdStoreImplementation"] = "DataStore",
			["UnrealCloudDDC:BlobIndexImplementation"] = "DataStore",
			["UnrealCloudDDC:ReplicationLogWriterImplementation"] = "Memory",
			["UnrealCloudDDC:StorageImplementations:0"] = "Memory",
			["UnrealCloudDDC:EventImplementation"] = "Local",
			["UnrealCloudDDC:DataStoreImplementation"] = "Filesystem",
			["DataStore:Enabled"] = "true", ["DataStore:RootDir"] = root,
			["DataStore:RefMergeWritesEnabled"] = "true", ["DataStore:DehydrationEnabled"] = "true",
			["DataStore:BlockPartitions:Enabled"] = "true",
			["DataStore:BlockPartitions:PayloadPaging:Enabled"] = "true",
			["DataStore:BlockPartitions:PayloadPaging:RootDir"] = Path.Combine(root, "payloads"),
			["DataStore:RebuildCron"] = "0 0 30 2 *",
			["DataStore:RemoteEndpoint"] = worker && kestrel ? _api!.Services.GetRequiredService<IServer>().Features.Get<IServerAddressesFeature>()!.Addresses.First() : "http://datastore/",
			["Kestrel:Endpoints:Http:Url"] = "http://127.0.0.1:0",
			["Kestrel:Endpoints:Http2:Url"] = "http://127.0.0.1:0",
			["Kestrel:Endpoints:Http2:Protocols"] = "Http1",
			["PayloadBuffering:FilesystemTempPayloadRoot"] = Path.Combine(root, "temp"),
			["Redis:Enabled"] = "false", ["CacheRef:Enabled"] = "false",
			["S3:BucketName"] = "tests-remote", ["S3:SiteBucketsPerStoragePool:shared-pool:test"] = "tests-remote",
		};
		for (int index = 0; index < remote.Length; index++)
		{
			settings[$"DataStore:RemoteTables:{index}"] = remote[index].ToString();
		}
		IConfiguration configuration = new ConfigurationBuilder().AddJsonFile("appsettings.Testing.json").AddInMemoryCollection(settings).Build();
		Serilog.Core.Logger logger = new LoggerConfiguration().ReadFrom.Configuration(configuration).CreateLogger();
		IHost host = TrackHost(new HostBuilder().ConfigureWebHost(web =>
		{
			if (kestrel && !worker)
			{
				web.UseKestrel();
			}
			else
			{
				web.UseTestServer();
			}
			web.UseConfiguration(configuration).UseEnvironment("Testing")
				.ConfigureServices(services => services.AddSerilog(logger, dispose: true)).UseStartup<JupiterStartup>().ConfigureTestServices(services =>
				{
					services.AddSingleton<IDataStoreObjectStore>(new InMemoryDataStoreObjectStore());
					services.AddSingleton(Mock.Of<INamespacePolicyResolver>(p => p.GetPoliciesForNs(It.IsAny<NamespaceId>()) == new NamespacePolicy { StoragePool = "shared-pool", AllowOverwritesOfRefs = false }));
					services.AddSingleton<IReferenceResolver>(p => new CountingResolver(ActivatorUtilities.CreateInstance<ReferenceResolver>(p), worker ? _workerResolver : _apiResolver, p.GetRequiredService<DataStoreRequestPolicy>()));
					services.AddAuthentication(options =>
					{
						options.DefaultAuthenticateScheme = "remote-test";
						options.DefaultChallengeScheme = "remote-test";
					}).AddScheme<AuthenticationSchemeOptions, RemoteDataStoreAuthenticationHandler>("remote-test", _ => { });
					if (worker)
					{
						services.AddSingleton(new DataStoreRequestPolicy(Mock.Of<IHttpContextAccessor>(a => a.HttpContext == _workerPolicyContext)));
						services.AddSingleton<IServiceCredentials>(_credentials);
						IHttpClientBuilder client = services.AddHttpClient("DataStore").AddHttpMessageHandler(() => new CaptureHandler(_requests,
							(request, response, token) => _afterResponse?.Invoke(request, response, token) ?? Task.CompletedTask));
						if (!kestrel)
						{
							client.ConfigurePrimaryHttpMessageHandler(() => _api!.GetTestServer().CreateHandler());
						}
					}
				});
		}).Build());
		await host.StartAsync();
		return host;
	}

	private sealed class Credentials : IServiceCredentials
	{
		public string? Token { get; set; } = "both";
		public Task<string?> GetTokenAsync(CancellationToken cancellationToken = default) => Task.FromResult(Token);
		public string GetAuthenticationScheme() => "Bearer";
	}

	private sealed class CaptureHandler : DelegatingHandler
	{
		private readonly ConcurrentQueue<string> _requests;
		private readonly Func<HttpRequestMessage, HttpResponseMessage, CancellationToken, Task> _afterResponse;
		public CaptureHandler(ConcurrentQueue<string> requests, Func<HttpRequestMessage, HttpResponseMessage, CancellationToken, Task> afterResponse)
			=> (_requests, _afterResponse) = (requests, afterResponse);
		protected override async Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
		{
			_requests.Enqueue(request.Method + " " + request.RequestUri!.AbsolutePath);
			HttpResponseMessage response = await base.SendAsync(request, cancellationToken);
			try
			{
				await _afterResponse(request, response, cancellationToken);
				return response;
			}
			catch
			{
				response.Dispose();
				throw;
			}
		}
	}

	private sealed class ResolverCounter
	{
		public int Calls;
		public int ForcedCalls;
	}

	private sealed class CountingResolver : IReferenceResolver
	{
		private readonly IReferenceResolver _inner;
		private readonly ResolverCounter _counter;
		private readonly DataStoreRequestPolicy _policy;
		public CountingResolver(IReferenceResolver inner, ResolverCounter counter, DataStoreRequestPolicy policy) => (_inner, _counter, _policy) = (inner, counter, policy);
		public IAsyncEnumerable<ReferenceResolutionItem> ResolveReferencesAsync(NamespaceId ns, CbObject cb, CancellationToken cancellationToken = default)
		{
			Interlocked.Increment(ref _counter.Calls);
			if (_policy.UseDataStore)
			{
				Interlocked.Increment(ref _counter.ForcedCalls);
			}
			return _inner.ResolveReferencesAsync(ns, cb, cancellationToken);
		}
		public IAsyncEnumerable<AttachmentResolutionItem> GetAttachmentsAsync(NamespaceId ns, CbObject cb, CancellationToken cancellationToken) => _inner.GetAttachmentsAsync(ns, cb, cancellationToken);
		public Task<BlobId[]?> ResolveIdAsync(NamespaceId ns, BlobId blobId, CancellationToken cancellationToken) => _inner.ResolveIdAsync(ns, blobId, cancellationToken);
	}
}

public sealed class RemoteDataStoreAuthenticationHandler : AuthenticationHandler<AuthenticationSchemeOptions>
{
	public RemoteDataStoreAuthenticationHandler(IOptionsMonitor<AuthenticationSchemeOptions> options, ILoggerFactory logger, UrlEncoder encoder) : base(options, logger, encoder) { }
	protected override Task<AuthenticateResult> HandleAuthenticateAsync()
	{
		string header = Request.Headers.Authorization.ToString();
		if (!header.StartsWith("Bearer ", StringComparison.Ordinal))
		{
			return Task.FromResult(AuthenticateResult.NoResult());
		}
		ClaimsPrincipal principal = new ClaimsPrincipal(new ClaimsIdentity(new[] { new Claim("role", header[7..]) }, Scheme.Name));
		return Task.FromResult(AuthenticateResult.Success(new AuthenticationTicket(principal, Scheme.Name)));
	}
}
