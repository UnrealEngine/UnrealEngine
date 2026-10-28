// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.AspNet;
using EpicGames.Serialization;
using Jupiter.Common;
using Jupiter.Controllers;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Jupiter.Tests.Functional;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.TestHost;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Serilog;

namespace Jupiter.FunctionalTests.Replication;

[TestClass]
[DoNotParallelize]
public class DataStoreMergeReplicationTests : FunctionalTestBase
{
	private static readonly KeyspaceId Keyspace = new("test-namespace-datastore-fs");
	private static readonly DataStorePartitionKey Key = DataStoreRefRecord.GetPartitionKey(RefId.FromName("key"));
	private readonly List<string> _roots = new();

	private async Task<IHost> CreateHostAsync(InMemoryDataStoreObjectStore objects, bool paged = false, bool allDataStore = false, string site = "test")
	{
		string root = Path.Combine(Path.GetTempPath(), "merge-replication-" + Guid.NewGuid().ToString("N"));
		_roots.Add(root);
		Dictionary<string, string?> settings = new()
		{
			["UnrealCloudDDC:ReferencesDbImplementation"] = "DataStore",
			["UnrealCloudDDC:ContentIdStoreImplementation"] = allDataStore ? "DataStore" : "Memory",
			["UnrealCloudDDC:BlobIndexImplementation"] = allDataStore ? "DataStore" : "Memory",
			["UnrealCloudDDC:ReplicationLogWriterImplementation"] = "Memory",
			["UnrealCloudDDC:DataStoreImplementation"] = "Filesystem",
			["UnrealCloudDDC:EventImplementation"] = "Local",
			["UnrealCloudDDC:EnableForceSubmitRefBlobToBlobStore"] = "false",
			["CacheRef:Enabled"] = "false",
			["Jupiter:CurrentSite"] = site,
			[$"Namespaces:Policies:{Keyspace}:AllowOverwritesOfRefs"] = "true",
			["DataStore:Enabled"] = "false",
			["DataStore:RefMergeWritesEnabled"] = "true",
			["DataStore:DehydrationEnabled"] = "true",
			["DataStore:RootDir"] = root,
			["DataStore:BlockPartitions:Enabled"] = paged.ToString(),
			["DataStore:BlockPartitions:PayloadPaging:Enabled"] = paged.ToString(),
			["DataStore:BlockPartitions:PayloadPaging:RootDir"] = Path.Combine(root, "payloads"),
			["Redis:Enabled"] = "false",
		};
		IConfigurationRoot configuration = new ConfigurationBuilder().AddJsonFile("appsettings.Testing.json", true).AddInMemoryCollection(settings).Build();
		IHost host = TrackHost(new HostBuilder().ConfigureWebHost(web => web.UseTestServer().UseConfiguration(configuration)
			.UseEnvironment("Testing").UseStartup<JupiterStartup>().ConfigureTestServices(services =>
			{
				services.AddSerilog((_, logger) => logger.ReadFrom.Configuration(configuration));
				services.AddSingleton<IDataStoreObjectStore>(objects);
				services.AddSingleton<ILeaderElection>(new LeaderElectionStub(true));
			})).Build());
		await host.StartAsync();
		return host;
	}

	[TestCleanup]
	public async Task CleanupAsync()
	{
		await CleanupHostsAsync();
		foreach (string root in _roots)
		{
			if (Directory.Exists(root))
			{
				Directory.Delete(root, true);
			}
		}
	}

	private static DataStoreRefRecord Record(byte version)
	{
		byte[] id = new byte[12];
		id[^1] = version;
		byte[] payload = CbObject.Empty.GetView().ToArray();
		return new(BlobId.FromBlob(payload), payload) { Metadata = new(new CbObjectId(id), DateTime.UtcNow.AddDays(-8).Ticks, false, false) };
	}

	private static byte[] Segment(DataStoreRefRecord record)
	{
		using MemoryStream stream = new();
		new CbObjectStreamHeader().WriteToStream(stream);
		using BinaryWriter writer = new(stream);
		byte[] payload = DataStoreRefRecord.Serialize(record);
		writer.Write(Key.ToByteArray());
		writer.Write(payload.Length);
		writer.Write(payload);
		return stream.ToArray();
	}

	private static DataStoreReplicator Replicator(IHost host, IHttpClientFactory clients, string source = "source", int parallelism = 2, TableType type = TableType.Ref)
		=> ActivatorUtilities.CreateInstance<DataStoreReplicator>(host.Services, new ReplicatorSettings
		{
			Version = ReplicatorVersion.DataStore,
			SourceSite = source, MaxParallelReplications = parallelism,
			ReplicatorName = Guid.NewGuid().ToString("N"), NamespaceToReplicate = "datastore",
			DataStoreTableTypes = new[] { type.ToString(), "Blob", "ImportReceipt" },
		}, new ClusterSettings
		{
			Peers = { new PeerSettings { Name = source, Endpoints = { new PeerEndpoints { Url = new Uri("http://localhost") } } } },
		}, clients);

	private static async Task<DataStoreRefRecord> ReadAsync(IHost host)
	{
		DataStorePartitionValue value = (await host.Services.GetRequiredService<IDataStoreTableService>().GetTableByType<DataStoreRefRecord>()
			.ReadWithoutRefreshAsync(Keyspace, "bucket", Key, default))!.Value;
		value.AsObject(out DataStoreRefRecord record);
		return record;
	}

	private static Task FlushRefsAsync(IHost host) => host.Services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(Keyspace, TableType.Ref, "bucket").FlushAsync();
	private static int RefSegments(InMemoryDataStoreObjectStore objects) => objects.StoredPaths.Count(path => path.StartsWith("Objects/Ref/", StringComparison.Ordinal));

	[TestMethod]
	[DataRow(false, false, false)]
	[DataRow(false, false, true)]
	[DataRow(false, true, false)]
	[DataRow(false, true, true)]
	[DataRow(true, false, false)]
	[DataRow(true, false, true)]
	[DataRow(true, true, false)]
	[DataRow(true, true, true)]
	public async Task HttpPutReportsSubmittedNeedsAndFinalizeRequiresExactHashAsync(bool paged, bool batch, bool replaceFinalized)
	{
		IHost host = await CreateHostAsync(new(), paged, allDataStore: true);
		using HttpClient client = host.GetTestServer().CreateClient();
		if (replaceFinalized)
		{
			CbObject original = CbObject.Build(writer => writer.WriteString("version", "original"));
			Assert.AreEqual(0, (await PutRefAsync(client, original, batch)).Needs.Length);
		}
		byte[] dependency = new byte[] { 42 };
		BlobId dependencyHash = BlobId.FromBlob(dependency);
		CbObject payload = CbObject.Build(writer => writer.WriteBinaryAttachment("attachment", dependencyHash.AsIoHash()));
		BlobId hash = BlobId.FromBlob(payload.GetView().ToArray());
		AssertNeeds(await PutRefAsync(client, payload, batch), dependencyHash);
		DataStoreRefRecord before = await ReadAsync(host);
		Assert.AreEqual(replaceFinalized, before.Metadata.IsFinalized);
		Assert.AreEqual(hash.AsIoHash(), before.BlobHash);
		using (HttpResponseMessage wrongHash = await client.PostAsync(FinalizeUri(BlobId.FromBlob(CbObject.Empty.GetView().ToArray())), null))
		{
			Assert.AreEqual(HttpStatusCode.BadRequest, wrongHash.StatusCode);
		}
		AssertNeeds(await FinalizeRefAsync(client, hash), dependencyHash);
		Assert.AreEqual(before.Metadata, (await ReadAsync(host)).Metadata);
		Assert.IsFalse(await host.Services.GetRequiredService<IBlobIndex>().BlobExistsInRegionAsync(Keyspace.ToNamespaceId(), dependencyHash));
		using (ByteArrayContent content = new(dependency))
		{
			content.Headers.ContentType = new MediaTypeHeaderValue("application/octet-stream");
			using HttpResponseMessage upload = await client.PutAsync(new Uri($"api/v1/blobs/{Keyspace}/{dependencyHash}", UriKind.Relative), content);
			await upload.EnsureSuccessStatusCodeWithMessageAsync();
		}
		Assert.AreEqual(0, (await FinalizeRefAsync(client, hash)).Needs.Length);
		DataStoreRefRecord after = await ReadAsync(host);
		Assert.AreEqual(before.Metadata with { IsFinalized = true }, after.Metadata);
		await FlushRefsAsync(host);
		Assert.IsTrue(await host.Services.GetRequiredService<IDataStoreTableService>().DehydratePrefixIfIdleAsync(TableType.Ref, Keyspace, "bucket", TimeSpan.Zero, default));
		Assert.AreEqual(after.Metadata, (await ReadAsync(host)).Metadata);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task ApiRecordsForwardThroughHubWithoutInventingUseOrBlobPresenceAsync(bool paged)
	{
		InMemoryDataStoreObjectStore sourceObjects = new(), hubObjects = new(), spokeObjects = new();
		IHost source = await CreateHostAsync(sourceObjects, paged, allDataStore: true, site: "source");
		IHost hub = await CreateHostAsync(hubObjects, paged, allDataStore: true, site: "hub");
		IHost spoke = await CreateHostAsync(spokeObjects, paged, allDataStore: true, site: "spoke");
		NamespaceId ns = Keyspace.ToNamespaceId();
		byte[] dependency = new byte[] { 42 };
		BlobId blob = BlobId.FromBlob(dependency);
		ContentId cid = ContentId.FromBlobIdentifier(BlobId.FromBlob(new byte[] { 43 }));
		await source.Services.GetRequiredService<IBlobService>().PutObjectAsync(ns, dependency, blob);
		await source.Services.GetRequiredService<IContentIdStore>().PutAsync(ns, cid, new[] { blob }, 1, 1);
		CbObject payload = CbObject.Build(writer => writer.WriteBinaryAttachment("attachment", cid.AsIoHash()));
		BlobId hash = BlobId.FromBlob(payload.GetView().ToArray());
		using (HttpClient client = source.GetTestServer().CreateClient())
		{
			Assert.AreEqual(0, (await PutRefAsync(client, payload, batch: false)).Needs.Length);
		}
		DataStoreRefRecord original = await ReadAsync(source);
		Assert.IsTrue(original.Metadata.IsFinalized);
		await FlushAllAsync(source, TableType.Ref, TableType.Cid, TableType.Blob);
		Assert.IsTrue(sourceObjects.StoredPaths.Any(path => path.StartsWith("Objects/Blob/", StringComparison.Ordinal)));
		await ReplicateRefsAndCidsAsync(source, hub, "source");
		await FlushAllAsync(hub, TableType.Ref, TableType.Cid);
		await ReplicateRefsAndCidsAsync(hub, spoke, "hub");
		await FlushAllAsync(spoke, TableType.Ref, TableType.Cid);
		foreach (IHost destination in new[] { hub, spoke })
		{
			DataStoreRefRecord retained = await ReadAsync(destination);
			Assert.AreEqual(original.Metadata, retained.Metadata, "Forwarding must preserve source use evidence and mutation identity.");
			CollectionAssert.AreEqual(original.Blob, retained.Blob);
			ContentIdMapping[] mappings = await destination.Services.GetRequiredService<IContentIdStore>().GetContentIdMappingsAsync(ns, cid).ToArrayAsync();
			Assert.AreEqual(1, mappings.Length);
			CollectionAssert.AreEqual(new[] { blob }, mappings[0].ReferencedBlobs);
			Assert.IsFalse(await destination.Services.GetRequiredService<IBlobIndex>().BlobExistsInRegionAsync(ns, blob));
			Assert.IsFalse(await destination.Services.GetRequiredService<IBlobService>().ExistsAsync(ns, blob, ignoreRemoteBlobs: true));
			using HttpClient client = destination.GetTestServer().CreateClient();
			AssertNeeds(await FinalizeRefAsync(client, hash), cid);
			Assert.AreEqual(original.Metadata, (await ReadAsync(destination)).Metadata);
		}
		await ReplicateRefsAndCidsAsync(spoke, hub, "spoke");
		await ReplicateRefsAndCidsAsync(hub, source, "hub");
		await FlushAllAsync(hub, TableType.Ref, TableType.Cid, TableType.Blob);
		await FlushAllAsync(source, TableType.Ref, TableType.Cid);
		Assert.AreEqual(1, RefSegments(sourceObjects));
		Assert.AreEqual(1, RefSegments(hubObjects));
		Assert.IsFalse(hubObjects.StoredPaths.Any(path => path.StartsWith("Objects/Blob/", StringComparison.Ordinal)));
		Assert.IsFalse(spokeObjects.StoredPaths.Any(path => path.StartsWith("Objects/Blob/", StringComparison.Ordinal)));
		await spoke.Services.GetRequiredService<IBlobService>().PutObjectAsync(ns, dependency, blob);
		List<BlobId> found = new();
		RefWriteResult completed = await spoke.Services.GetRequiredService<IRefService>().FinalizeAsync(ns, new BucketId("bucket"), RefId.FromName("key"), hash, found.Add);
		Assert.IsTrue(completed.IsComplete);
		CollectionAssert.AreEqual(new[] { blob }, found);
		Assert.AreEqual(original.Metadata, (await ReadAsync(spoke)).Metadata);
		Assert.IsTrue(await spoke.Services.GetRequiredService<IBlobIndex>().BlobExistsInRegionAsync(ns, blob));
	}

	private static async Task ReplicateRefsAndCidsAsync(IHost source, IHost destination, string site)
	{
		foreach (TableType type in new[] { TableType.Ref, TableType.Cid })
		{
			using DataStoreReplicator replicator = Replicator(destination, new ClientFactory(() => source.GetTestServer().CreateClient()), site, type: type);
			Assert.IsTrue(await replicator.TriggerNewReplicationsAsync());
			Assert.IsFalse(await replicator.TriggerNewReplicationsAsync());
		}
	}

	private static async Task FlushAllAsync(IHost host, params TableType[] types)
	{
		foreach (IDataStoreTableLog log in host.Services.GetRequiredService<IDataStoreTableLogService>().GetAllLogs())
		{
			if (types.Contains(log.Type))
			{
				await log.FlushAsync();
			}
		}
	}

	private static void AssertNeeds(PutObjectResponse response, ContentHash missing)
	{
		Assert.AreEqual(1, response.Needs.Length);
		Assert.AreEqual(missing.ToString(), response.Needs[0].ToString());
	}

	private static Uri FinalizeUri(BlobId hash) => new($"api/v1/refs/{Keyspace}/bucket/{RefId.FromName("key")}/finalize/{hash}.uecb", UriKind.Relative);

	private static async Task<PutObjectResponse> FinalizeRefAsync(HttpClient client, BlobId hash)
	{
		using HttpResponseMessage response = await client.PostAsync(FinalizeUri(hash), null);
		await response.EnsureSuccessStatusCodeWithMessageAsync();
		return CbSerializer.Deserialize<PutObjectResponse>(await response.Content.ReadAsByteArrayAsync());
	}

	private static async Task<PutObjectResponse> PutRefAsync(HttpClient client, CbObject payload, bool batch)
	{
		BlobId hash = BlobId.FromBlob(payload.GetView().ToArray());
		CbObject body = batch ? CbObject.Build(writer =>
		{
			writer.BeginArray("ops");
			writer.BeginObject();
			writer.WriteInteger("opId", 0);
			writer.WriteString("op", "PUT");
			writer.WriteString("bucket", "bucket");
			writer.WriteString("key", RefId.FromName("key").ToString());
			writer.WriteObject("payload", payload);
			writer.WriteHash("payloadHash", hash.AsIoHash());
			writer.EndObject();
			writer.EndArray();
		}) : payload;
		using ByteArrayContent content = new(body.GetView().ToArray());
		content.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompactBinary);
		content.Headers.Add(CommonHeaders.HashHeaderName, hash.ToString());
		using HttpResponseMessage response = batch
			? await client.PostAsync(new Uri($"api/v1/refs/{Keyspace}", UriKind.Relative), content)
			: await client.PutAsync(new Uri($"api/v1/refs/{Keyspace}/bucket/{RefId.FromName("key")}.uecb", UriKind.Relative), content);
		await response.EnsureSuccessStatusCodeWithMessageAsync();
		byte[] bytes = await response.Content.ReadAsByteArrayAsync();
		if (!batch)
		{
			return CbSerializer.Deserialize<PutObjectResponse>(bytes);
		}
		BatchOpsResponse operations = CbSerializer.Deserialize<BatchOpsResponse>(bytes);
		BatchOpsResponse.OpResponses result = operations.Results.Single();
		Assert.AreEqual(0U, result.OpId);
		Assert.AreEqual(200, result.StatusCode, result.Response.ToJson());
		return CbSerializer.Deserialize<PutObjectResponse>(result.Response);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task FailedSegmentsRetryAndRegionalFlushesForwardWithoutEchoWritesAsync(bool paged)
	{
		InMemoryDataStoreObjectStore hubObjects = new();
		IHost hub = await CreateHostAsync(hubObjects, paged);
		using InventoryHandler source = new();
		byte[] damaged = Segment(Record(1));
		damaged[16 + 24 + 24] = 255;
		DataStoreSegmentReplicationLogEvent bad = source.Add(damaged);
		DataStoreRefRecord latest = Record(2);
		DataStoreSegmentReplicationLogEvent good = source.Add(Segment(latest));
		using (DataStoreReplicator importer = Replicator(hub, new ClientFactory(() => new HttpClient(source, false))))
		{
			Assert.IsTrue(await importer.TriggerNewReplicationsAsync());
			Assert.AreEqual(latest.Metadata, (await ReadAsync(hub)).Metadata);
			Assert.IsFalse(hubObjects.Contains($"Objects/Ref/{Keyspace}/bucket/{good.SegmentId}.bulk"));
			await FlushRefsAsync(hub);
			Assert.AreEqual(1, RefSegments(hubObjects));
			source.Bytes[bad.SegmentId.ToString()] = Segment(Record(1));
			Assert.IsTrue(await importer.TriggerNewReplicationsAsync(), "The high water mark cannot skip an earlier failed segment.");
			Assert.AreEqual(2, source.Downloads[bad.SegmentId.ToString()]);
			Assert.AreEqual(1, source.Downloads[good.SegmentId.ToString()]);
			Assert.IsFalse(await importer.TriggerNewReplicationsAsync());
			await FlushRefsAsync(hub);
			Assert.AreEqual(1, RefSegments(hubObjects), "Receipt-only work creates no Ref segment.");
		}
		DataStoreTable<DataStoreImportReceipt> receipts = hub.Services.GetRequiredService<IDataStoreTableService>().GetTableByType<DataStoreImportReceipt>();
		foreach (string prefix in receipts.GetPrefixesForNamespaceAsync(Keyspace, default))
		{
			await hub.Services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(Keyspace, TableType.ImportReceipt, prefix).FlushAsync();
		}
		string receiptPath = hubObjects.StoredPaths.First(path => path.StartsWith("Objects/ImportReceipt/", StringComparison.Ordinal));
		using (HttpClient client = hub.GetTestServer().CreateClient())
		{
			using HttpResponseMessage list = await client.GetAsync(new Uri("api/v1/replication-log/datastore/ImportReceipt/segments", UriKind.Relative));
			Assert.AreEqual(HttpStatusCode.NotFound, list.StatusCode);
			string[] parts = receiptPath.Split('/');
			using HttpResponseMessage download = await client.GetAsync(new Uri($"api/v1/replication-log/datastore/ImportReceipt/{parts[2]}/{parts[3]}/{Path.GetFileNameWithoutExtension(parts[4])}", UriKind.Relative));
			Assert.AreEqual(HttpStatusCode.NotFound, download.StatusCode);
		}
		InMemoryDataStoreObjectStore spokeObjects = new();
		IHost spoke = await CreateHostAsync(spokeObjects, paged);
		using (DataStoreReplicator onward = Replicator(spoke, new ClientFactory(() => hub.GetTestServer().CreateClient()), "hub"))
		{
			Assert.IsTrue(await onward.TriggerNewReplicationsAsync());
			Assert.AreEqual(latest.Metadata, (await ReadAsync(spoke)).Metadata);
			await FlushRefsAsync(spoke);
			Assert.AreEqual(1, RefSegments(spokeObjects));
		}
		using (DataStoreReplicator returning = Replicator(hub, new ClientFactory(() => spoke.GetTestServer().CreateClient()), "spoke"))
		{
			Assert.IsTrue(await returning.TriggerNewReplicationsAsync());
			await FlushRefsAsync(hub);
			Assert.AreEqual(1, RefSegments(hubObjects));
			Assert.AreEqual(latest.Metadata, (await ReadAsync(hub)).Metadata);
		}
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task CidRegionalFlushesForwardWithoutEchoWritesAsync(bool paged)
	{
		InMemoryDataStoreObjectStore hubObjects = new();
		IHost hub = await CreateHostAsync(hubObjects, paged);
		DataStoreCidRecord record = new(BlobId.FromBlob(new byte[] { 1 }));
		byte[] bytes = DataStoreSegmentTestData.CreateRecordSegmentBytes(Key, DataStoreCidRecord.Serialize(record));
		using InventoryHandler source = new();
		DataStoreSegmentReplicationLogEvent incoming = source.Add(bytes, type: TableType.Cid);
		using (DataStoreReplicator importer = Replicator(hub, new ClientFactory(() => new HttpClient(source, false)), type: TableType.Cid))
		{
			Assert.IsTrue(await importer.TriggerNewReplicationsAsync());
			await hub.Services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(Keyspace, TableType.Cid, "bucket").FlushAsync();
			Assert.IsFalse(hubObjects.Contains($"Objects/Cid/{Keyspace}/bucket/{incoming.SegmentId}.bulk"));
			Assert.AreEqual(1, hubObjects.StoredPaths.Count(path => path.StartsWith("Objects/Cid/", StringComparison.Ordinal)));
		}
		InMemoryDataStoreObjectStore spokeObjects = new();
		IHost spoke = await CreateHostAsync(spokeObjects, paged);
		using (DataStoreReplicator onward = Replicator(spoke, new ClientFactory(() => hub.GetTestServer().CreateClient()), "hub", type: TableType.Cid))
		{
			Assert.IsTrue(await onward.TriggerNewReplicationsAsync());
			DataStorePartitionValue value = (await spoke.Services.GetRequiredService<IDataStoreTableService>().GetTableByType<DataStoreCidRecord>()
				.ReadWithoutRefreshAsync(Keyspace, "bucket", Key, default))!.Value;
			value.AsObject(out DataStoreCidRecord actual);
			Assert.AreEqual(record, actual);
			await spoke.Services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(Keyspace, TableType.Cid, "bucket").FlushAsync();
			Assert.AreEqual(1, spokeObjects.StoredPaths.Count(path => path.StartsWith("Objects/Cid/", StringComparison.Ordinal)));
		}
		using DataStoreReplicator returning = Replicator(hub, new ClientFactory(() => spoke.GetTestServer().CreateClient()), "spoke", type: TableType.Cid);
		Assert.IsTrue(await returning.TriggerNewReplicationsAsync());
		await hub.Services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(Keyspace, TableType.Cid, "bucket").FlushAsync();
		Assert.AreEqual(1, hubObjects.StoredPaths.Count(path => path.StartsWith("Objects/Cid/", StringComparison.Ordinal)));
	}

	[TestMethod]
	public async Task OversizedDownloadStopsAtAdvertisedSizeAndCanRetryAsync()
	{
		IHost host = await CreateHostAsync(new());
		using InventoryHandler source = new();
		byte[] valid = DataStoreSegmentTestData.CreateEmptySegmentBytes();
		DataStoreSegmentReplicationLogEvent segment = source.Add(valid);
		source.Bytes[segment.SegmentId.ToString()] = new byte[1024 * 1024];
		CountingReadStream? downloaded = null;
		source.CreateContent = bytes => new StreamContent(downloaded = new CountingReadStream(bytes));
		using DataStoreReplicator importer = Replicator(host, new ClientFactory(() => new HttpClient(source, false)));
		Assert.IsFalse(await importer.TriggerNewReplicationsAsync());
		Assert.IsNotNull(downloaded);
		Assert.AreEqual(valid.Length + 1, downloaded.BytesRead, "A bad response must not be buffered or copied beyond the advertised length and one-byte EOF probe.");
		source.Bytes[segment.SegmentId.ToString()] = valid;
		Assert.IsTrue(await importer.TriggerNewReplicationsAsync(), "An oversized download must not receive a completion receipt.");
		Assert.IsFalse(await importer.TriggerNewReplicationsAsync());
		Assert.AreEqual(2, source.Downloads[segment.SegmentId.ToString()]);
	}

	[TestMethod]
	public async Task StalledInventoryBodyTimesOutAndCanRetryAsync()
	{
		IHost host = await CreateHostAsync(new());
		using InventoryHandler source = new();
		source.Add(DataStoreSegmentTestData.CreateEmptySegmentBytes());
		source.CreateInventoryContent = () => new StreamContent(new CountingReadStream(Array.Empty<byte>()) { StallReads = true });
		using DataStoreReplicator importer = Replicator(host, new ClientFactory(() => new HttpClient(source, false) { Timeout = TimeSpan.FromSeconds(1) }));
		try
		{
			await Assert.ThrowsAsync<OperationCanceledException>(() => importer.TriggerNewReplicationsAsync().WaitAsync(TimeSpan.FromSeconds(10)));
		}
		finally
		{
			await importer.StopReplicatingAsync().WaitAsync(TimeSpan.FromSeconds(10));
		}
		Assert.AreEqual(0, source.Downloads.Count);
		source.CreateInventoryContent = null;
		Assert.IsTrue(await importer.TriggerNewReplicationsAsync());
	}

	private sealed class CountingReadStream : Stream
	{
		private readonly byte[] _bytes;
		public CountingReadStream(byte[] bytes) => _bytes = bytes;
		public int BytesRead { get; private set; }
		public bool StallReads { get; init; }
		public override bool CanRead => true;
		public override bool CanSeek => false;
		public override bool CanWrite => false;
		public override long Length => _bytes.Length;
		public override long Position { get => BytesRead; set => throw new NotSupportedException(); }
		public override int Read(byte[] buffer, int offset, int count)
		{
			int length = Math.Min(count, _bytes.Length - BytesRead);
			_bytes.AsSpan(BytesRead, length).CopyTo(buffer.AsSpan(offset, count));
			BytesRead += length;
			return length;
		}
		public override async ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default)
		{
			if (StallReads)
			{
				await Task.Delay(Timeout.InfiniteTimeSpan, cancellationToken);
			}
			cancellationToken.ThrowIfCancellationRequested();
			int length = Math.Min(buffer.Length, _bytes.Length - BytesRead);
			_bytes.AsMemory(BytesRead, length).CopyTo(buffer);
			BytesRead += length;
			return length;
		}
		public override void Flush() => throw new NotSupportedException();
		public override long Seek(long offset, SeekOrigin origin) => throw new NotSupportedException();
		public override void SetLength(long value) => throw new NotSupportedException();
		public override void Write(byte[] buffer, int offset, int count) => throw new NotSupportedException();
	}

	[TestMethod]
	public async Task PollingBoundsPartitionConcurrencyAndCancellationCanResumeAsync()
	{
		IHost host = await CreateHostAsync(new());
		using InventoryHandler source = new();
		for (int i = 0; i < 5; i++)
		{
			source.Add(DataStoreSegmentTestData.CreateEmptySegmentBytes(), "bucket" + i);
		}
		source.Gate = new(TaskCreationOptions.RunContinuationsAsynchronously);
		using DataStoreReplicator importer = Replicator(host, new ClientFactory(() => new HttpClient(source, false)));
		Task<bool> run = importer.TriggerNewReplicationsAsync();
		await source.TwoDownloads.Task.WaitAsync(TimeSpan.FromSeconds(10));
		Assert.IsFalse(await importer.TriggerNewReplicationsAsync());
		Assert.AreEqual(2, source.Downloads.Values.Sum());
		await importer.StopReplicatingAsync().WaitAsync(TimeSpan.FromSeconds(10));
		await Assert.ThrowsAsync<OperationCanceledException>(() => run);
		Assert.AreEqual(2, source.Peak);
		source.Gate = null;
		Assert.IsTrue(await importer.TriggerNewReplicationsAsync());
		Assert.IsFalse(await importer.TriggerNewReplicationsAsync());
		Assert.AreEqual(7, source.Downloads.Values.Sum());
	}

	private sealed class ClientFactory : IHttpClientFactory
	{
		private readonly Func<HttpClient> _create;
		public ClientFactory(Func<HttpClient> create) => _create = create;
		public HttpClient CreateClient(string name) => _create();
	}

	private sealed class InventoryHandler : HttpMessageHandler
	{
		private int _active;
		private int _peak;
		public int Peak => Volatile.Read(ref _peak);
		public Func<byte[], HttpContent>? CreateContent { get; set; }
		public Func<HttpContent>? CreateInventoryContent { get; set; }
		public Dictionary<string, byte[]> Bytes { get; } = new();
		public ConcurrentDictionary<string, int> Downloads { get; } = new();
		public List<DataStoreSegmentReplicationLogEvent> Events { get; } = new();
		public TaskCompletionSource TwoDownloads { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
		public TaskCompletionSource? Gate { get; set; }
		public DataStoreSegmentReplicationLogEvent Add(byte[] bytes, string prefix = "bucket", TableType type = TableType.Ref)
		{
			DataStoreSegmentReplicationLogEvent segment = new(Keyspace, type, prefix, DataStoreSegmentId.NewId(), bytes.Length);
			Events.Add(segment);
			Bytes.Add(segment.SegmentId.ToString(), bytes);
			return segment;
		}
		protected override async Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
		{
			string path = request.RequestUri!.AbsolutePath;
			if (path.EndsWith("/segments", StringComparison.Ordinal))
			{
				Assert.IsTrue(path.Contains($"/{Events[0].Type}/", StringComparison.Ordinal));
				if (CreateInventoryContent is { } createInventory)
				{
					return new(HttpStatusCode.OK) { Content = createInventory() };
				}
				return new(HttpStatusCode.OK) { Content = new StringContent(JsonSerializer.Serialize(new DataStoreSegmentReplicationLogEvents(Events)), Encoding.UTF8, "application/json") };
			}
			string segment = path.Split('/')[^1];
			Downloads.AddOrUpdate(segment, 1, (_, count) => count + 1);
			int active = Interlocked.Increment(ref _active);
			int observed;
			do
			{
				observed = Volatile.Read(ref _peak);
			} while (active > observed && Interlocked.CompareExchange(ref _peak, active, observed) != observed);
			try
			{
				if (active == 2)
				{
					TwoDownloads.TrySetResult();
				}
				if (Gate is { } gate)
				{
					await gate.Task.WaitAsync(cancellationToken);
				}
				if (CreateContent is { } create)
				{
					return new(HttpStatusCode.OK) { Content = create(Bytes[segment]) };
				}
				return new(HttpStatusCode.OK) { Content = new ByteArrayContent(Bytes[segment]) };
			}
			finally
			{
				Interlocked.Decrement(ref _active);
			}
		}
	}
}
