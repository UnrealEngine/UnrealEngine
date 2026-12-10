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
using System.Threading;
using System.Threading.Tasks;
using EpicGames.AspNet;
using EpicGames.Serialization;
using Jupiter.Common;
using Jupiter.Common.Implementation;
using Jupiter.Controllers;
using Jupiter.DataStore;
using Jupiter.FunctionalTests.Replication;
using Jupiter.Implementation;
using Jupiter.Tests.Functional;
using Microsoft.AspNetCore.Hosting;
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

namespace Jupiter.FunctionalTests.References;

/// <summary>Exercises admission through production HTTP routing, Block selection and local durable logs.</summary>
[TestClass]
[DoNotParallelize]
public class DataStoreAdmissionTests : FunctionalTestBase
{
	private const string BlockPressureMessage = "Block partition pending entry limit would be exceeded";
	private static readonly NamespaceId s_namespace = new NamespaceId("test-namespace-datastore-rebuild");
	private static readonly BucketId s_bucket = new BucketId("admission");
	private static readonly RefId s_first = RefId.FromName("first");
	private static readonly RefId s_second = RefId.FromName("second");
	private static readonly RefId s_rejected = RefId.FromName("rejected");
	private static readonly CbObject s_payload = CbObject.Build(writer => writer.WriteString("value", "admission-test"));
	private static readonly BlobId s_hash = BlobId.FromBlob(s_payload.GetView().ToArray());
	private readonly string _root = Path.Combine(Path.GetTempPath(), "jupiter-api-admission", Guid.NewGuid().ToString("N"));
	private readonly InMemoryDataStoreObjectStore _objects = new InMemoryDataStoreObjectStore();
	private static KeyspaceId Keyspace => KeyspaceId.FromNamespace(s_namespace);

	[TestCleanup]
	public async Task CleanupFilesAsync()
	{
		await CleanupHostsAsync();
		if (Directory.Exists(_root))
		{
			Directory.Delete(_root, recursive: true);
		}
	}

	[TestMethod]
	public async Task PressureRejectsBeforeAppendAndRetrySurvivesRestartAsync()
	{
		IHost host = await StartHostAsync();
		using HttpClient client = host.GetTestClient();
		BlockMaintenanceService maintenance = host.Services.GetRequiredService<BlockMaintenanceService>();
		await WarmPartitionAsync(host);
		using (BlockMaintenanceBudget.Lease held = await HoldMaintenanceAsync(maintenance))
		{
			using HttpResponseMessage first = await PutAsync(client, s_first);
			await first.EnsureSuccessStatusCodeWithMessageAsync();
			byte[][] before = await DurableRecordsAsync(host);
			Assert.AreEqual(1, before.Length);
			using HttpResponseMessage rejected = await PutAsync(client, s_second);
			await AssertBusyAsync(rejected, BlockPressureMessage, prefix: true);
			using HttpResponseMessage stillRejected = await PutAsync(client, s_rejected);
			await AssertBusyAsync(stillRejected, BlockPressureMessage, prefix: true);
			byte[][] after = await DurableRecordsAsync(host);
			Assert.AreEqual(before.Length, after.Length);
			CollectionAssert.AreEqual(before[0], after[0], "Rejected writes changed durable record bytes.");
			await AssertReadAsync(client, s_first, HttpStatusCode.OK);
			await AssertReadAsync(client, s_second, HttpStatusCode.NotFound);
		}

		Assert.IsTrue(await TestWait.UntilAsync(() => maintenance.PendingWork == 0, TimeSpan.FromSeconds(10)), "Packing did not drain after releasing capacity.");
		using (HttpResponseMessage retried = await PutAsync(client, s_second))
		{
			await retried.EnsureSuccessStatusCodeWithMessageAsync();
		}
		using (HttpResponseMessage duplicate = await PutAsync(client, s_second))
		{
			await duplicate.EnsureSuccessStatusCodeWithMessageAsync();
		}
		Assert.AreEqual(2, (await DurableRecordsAsync(host)).Length, "Retrying an accepted payload appended a duplicate.");
		await CleanupHostsAsync();

		IHost restarted = await StartHostAsync();
		using HttpClient restartedClient = restarted.GetTestClient();
		await AssertReadAsync(restartedClient, s_first, HttpStatusCode.OK);
		await AssertReadAsync(restartedClient, s_second, HttpStatusCode.OK);
		await AssertReadAsync(restartedClient, s_rejected, HttpStatusCode.NotFound);
	}

	[TestMethod]
	public async Task ReferenceBatchReportsPressurePerOperationAsync()
	{
		IHost host = await StartHostAsync();
		using HttpClient client = host.GetTestClient();
		await WarmPartitionAsync(host);
		using BlockMaintenanceBudget.Lease held = await HoldMaintenanceAsync(host.Services.GetRequiredService<BlockMaintenanceService>());
		using HttpResponseMessage first = await PutAsync(client, s_first);
		await first.EnsureSuccessStatusCodeWithMessageAsync();
		CbWriter writer = new CbWriter();
		writer.BeginObject();
		writer.BeginUniformArray("ops", CbFieldType.Object);
		foreach ((int id, string operation, RefId key) in new[] { (1, "PUT", s_second), (2, "GET", s_first), (3, "HEAD", s_rejected) })
		{
			writer.BeginObject();
			writer.WriteInteger("opId", id);
			writer.WriteString("op", operation);
			writer.WriteString("bucket", s_bucket.ToString());
			writer.WriteString("key", key.ToString());
			if (operation == "PUT")
			{
				writer.WriteObject("payload", s_payload);
				writer.WriteHash("payloadHash", s_hash.AsIoHash());
			}
			writer.EndObject();
		}
		writer.EndUniformArray();
		writer.EndObject();
		using ByteArrayContent content = new ByteArrayContent(writer.ToByteArray());
		content.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompactBinary);
		using HttpResponseMessage result = await client.PostAsync(new Uri($"api/v1/refs/{s_namespace}", UriKind.Relative), content);
		await result.EnsureSuccessStatusCodeWithMessageAsync();
		Assert.AreEqual(HttpStatusCode.OK, result.StatusCode);
		BatchOpsResponse batch = CbSerializer.Deserialize<BatchOpsResponse>(await result.Content.ReadAsByteArrayAsync());
		Assert.AreEqual(3, batch.Results.Count);
		BatchOpsResponse.OpResponses rejected = batch.Results.Single(op => op.OpId == 1);
		Assert.AreEqual(503, rejected.StatusCode);
		Assert.AreEqual(503, rejected.Response["status"].AsInt32());
		StringAssert.StartsWith(rejected.Response["title"].AsString().ToString(), BlockPressureMessage, StringComparison.Ordinal);
		Assert.IsTrue(rejected.Response["stackTrace"].Equals(CbField.Empty));
		Assert.AreEqual(200, batch.Results.Single(op => op.OpId == 2).StatusCode);
		Assert.AreEqual(404, batch.Results.Single(op => op.OpId == 3).StatusCode);
		Assert.AreEqual(1, (await DurableRecordsAsync(host)).Length);
	}

	[TestMethod]
	[DataRow("capacity", HttpStatusCode.InternalServerError, false)]
	[DataRow("other", HttpStatusCode.InternalServerError, false)]
	[DataRow("wrapped", HttpStatusCode.ServiceUnavailable, false)]
	[DataRow("mixed", HttpStatusCode.InternalServerError, false)]
	[DataRow("remote", HttpStatusCode.ServiceUnavailable, false)]
	[DataRow("wrapped-remote", HttpStatusCode.ServiceUnavailable, false)]
	[DataRow("capacity", HttpStatusCode.InternalServerError, true)]
	[DataRow("other", HttpStatusCode.InternalServerError, true)]
	[DataRow("wrapped", HttpStatusCode.ServiceUnavailable, true)]
	[DataRow("mixed", HttpStatusCode.InternalServerError, true)]
	[DataRow("remote", HttpStatusCode.ServiceUnavailable, true)]
	[DataRow("wrapped-remote", HttpStatusCode.ServiceUnavailable, true)]
	public async Task ServiceFailuresUseSharedUnavailableHandlingAsync(string failure, HttpStatusCode expected, bool batch)
	{
		Exception exception = failure switch
		{
			"capacity" => new PartitionCapacityException("permanent capacity"),
			"wrapped" => new AggregateException(new AggregateException(new PartitionAdmissionException("pending storage"))),
			"remote" => new RemoteServiceException("pending storage", new InvalidOperationException("underlying failure")),
			"wrapped-remote" => new AggregateException(new AggregateException(new RemoteServiceException("pending storage"))),
			"mixed" => new AggregateException(new PartitionAdmissionException("pending storage"), new InvalidOperationException("unrelated failure")),
			_ => new InvalidOperationException("unrelated failure"),
		};
		Mock<IReferencesStore> store = new Mock<IReferencesStore>();
		store.Setup(s => s.PutAsync(It.IsAny<NamespaceId>(), It.IsAny<BucketId>(), It.IsAny<RefId>(), It.IsAny<BlobId>(), It.IsAny<byte[]>(), It.IsAny<bool>(), It.IsAny<bool>(), It.IsAny<CancellationToken>())).ThrowsAsync(exception);
		IHost host = await StartHostAsync(services => services.AddSingleton(store.Object));
		using HttpClient client = host.GetTestClient();
		if (batch)
		{
			BatchOps ops = new BatchOps
			{
				Ops = new[] { new BatchOps.BatchOp { OpId = 1, Op = BatchOps.BatchOp.Operation.PUT, Bucket = s_bucket, Key = s_first, Payload = s_payload, PayloadHash = s_hash } },
			};
			using ByteArrayContent content = new ByteArrayContent(CbSerializer.Serialize(ops).GetView().ToArray());
			content.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompactBinary);
			using HttpResponseMessage response = await client.PostAsync(new Uri($"api/v1/refs/{s_namespace}", UriKind.Relative), content);
			Assert.AreEqual(HttpStatusCode.OK, response.StatusCode, await response.Content.ReadAsStringAsync());
			BatchOpsResponse.OpResponses result = CbSerializer.Deserialize<BatchOpsResponse>(await response.Content.ReadAsByteArrayAsync()).Results.Single();
			Assert.AreEqual((int)expected, result.StatusCode);
			Assert.AreEqual((int)expected, result.Response["status"].AsInt32());
			if (expected == HttpStatusCode.ServiceUnavailable)
			{
				Assert.AreEqual("pending storage", result.Response["title"].AsString().ToString());
				Assert.IsTrue(result.Response["stackTrace"].Equals(CbField.Empty));
			}
		}
		else
		{
			using HttpResponseMessage response = await PutAsync(client, s_first);
			Assert.AreEqual(expected, response.StatusCode, await response.Content.ReadAsStringAsync());
			if (expected == HttpStatusCode.ServiceUnavailable)
			{
				await AssertBusyAsync(response);
			}
		}
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task BlobWritesReportPressureIncludingBatchWrappersAsync(bool batch)
	{
		Mock<IBlobService> store = new Mock<IBlobService>();
		store.Setup(s => s.PutObjectAsync(It.IsAny<NamespaceId>(), It.IsAny<IBufferedPayload>(), It.IsAny<BlobId>(), It.IsAny<BucketId?>(), It.IsAny<bool?>(), It.IsAny<CancellationToken>()))
			.ThrowsAsync(new PartitionAdmissionException("pending storage"));
		IHost host = await StartHostAsync(services => services.AddSingleton(store.Object));
		using HttpClient client = host.GetTestClient();
		if (batch)
		{
			using HttpResponseMessage response = await client.PostAsJsonAsync(new Uri("api/v1/blobs", UriKind.Relative), new
			{
				operations = new[] { new { op = "PUT", @namespace = s_namespace.ToString(), id = s_hash.ToString(), content = s_payload.GetView().ToArray() } },
			});
			await AssertBusyAsync(response);
		}
		else
		{
			using ByteArrayContent content = new ByteArrayContent(s_payload.GetView().ToArray());
			content.Headers.ContentType = new MediaTypeHeaderValue("application/octet-stream");
			using HttpResponseMessage response = await client.PutAsync(new Uri($"api/v1/blobs/{s_namespace}/{s_hash}", UriKind.Relative), content);
			await AssertBusyAsync(response);
		}
		store.Verify(s => s.PutObjectAsync(It.IsAny<NamespaceId>(), It.IsAny<IBufferedPayload>(), It.IsAny<BlobId>(), It.IsAny<BucketId?>(), It.IsAny<bool?>(), It.IsAny<CancellationToken>()), Times.Once);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task BlobBatchDeleteObservesCompletionAndFailureAsync(bool reject)
	{
		TaskCompletionSource started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource deletion = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		Mock<IBlobService> store = new Mock<IBlobService>();
		store.Setup(s => s.DeleteObjectAsync(s_namespace, s_hash, It.IsAny<CancellationToken>()))
			.Callback(() => started.TrySetResult()).Returns(deletion.Task);
		IHost host = await StartHostAsync(services => services.AddSingleton(store.Object));
		using HttpClient client = host.GetTestClient();
		Task<HttpResponseMessage> pending = client.PostAsJsonAsync(new Uri("api/v1/blobs", UriKind.Relative), new
		{
			operations = new[] { new { op = "DELETE", @namespace = s_namespace.ToString(), id = s_hash.ToString() } },
		});
		try
		{
			await started.Task.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.IsFalse(pending.IsCompleted, "Batch completed before the delete.");
			if (reject)
			{
				deletion.SetException(new PartitionAdmissionException("pending storage"));
			}
			else
			{
				deletion.SetResult();
			}
			using HttpResponseMessage response = await pending;
			if (reject)
			{
				await AssertBusyAsync(response);
			}
			else
			{
				await response.EnsureSuccessStatusCodeWithMessageAsync();
				Assert.AreEqual("[null]", await response.Content.ReadAsStringAsync());
			}
		}
		finally
		{
			deletion.TrySetResult();
		}
	}

	[TestMethod]
	public async Task ContentIdWritesReportPressureAsync()
	{
		Mock<IContentIdStore> store = new Mock<IContentIdStore>();
		store.Setup(s => s.PutAsync(It.IsAny<NamespaceId>(), It.IsAny<ContentId>(), It.IsAny<BlobId[]>(), It.IsAny<ulong>(), It.IsAny<ulong>(), It.IsAny<CancellationToken>()))
			.ThrowsAsync(new PartitionAdmissionException("pending storage"));
		IHost host = await StartHostAsync(services => services.AddSingleton(store.Object));
		using HttpClient client = host.GetTestClient();
		using HttpResponseMessage response = await client.PutAsync(new Uri($"api/v1/content-id/{s_namespace}/{s_hash}/update/{s_hash}/1/1", UriKind.Relative), null);
		await AssertBusyAsync(response);
	}

	[TestMethod]
	public async Task GalileoPreservesSuccessWhenSecondaryWriteIsRejectedAsync()
	{
		IHost host = await StartHostAsync(services => services.AddSingleton<IReferencesStore>(provider =>
			new GalileoReferencesStore(
				ActivatorUtilities.CreateInstance<MemoryReferencesStore>(provider),
				ActivatorUtilities.CreateInstance<DataStoreReferencesStore>(provider),
				Mock.Of<IOptionsMonitor<GalileoSettings>>(options => options.CurrentValue == new GalileoSettings { WriteOnly = true }),
				provider.GetRequiredService<ILogger<GalileoReferencesStore>>(), provider.GetRequiredService<GalileoRepairTelemetry>())));
		using HttpClient client = host.GetTestClient();
		await WarmPartitionAsync(host);
		using BlockMaintenanceBudget.Lease held = await HoldMaintenanceAsync(host.Services.GetRequiredService<BlockMaintenanceService>());
		using HttpResponseMessage first = await PutAsync(client, s_first);
		await first.EnsureSuccessStatusCodeWithMessageAsync();
		using HttpResponseMessage second = await PutAsync(client, s_second);
		await second.EnsureSuccessStatusCodeWithMessageAsync();
		await AssertReadAsync(client, s_second, HttpStatusCode.OK);
		Assert.IsNull(await Table(host).FindAsync(Keyspace, s_bucket.ToString(), DataStoreRefRecord.GetPartitionKey(s_second)), "The secondary write should have been rejected.");
		Assert.AreEqual(1, (await DurableRecordsAsync(host)).Length);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task ContentIdCandidatesCanBeStoredBeforeTheirBlobsAsync(bool datastore)
	{
		IHost host = await StartHostAsync(services =>
		{
			if (datastore)
			{
				services.AddSingleton<IContentIdStore>(provider => ActivatorUtilities.CreateInstance<DataStoreContentIdStore>(provider));
			}
		});
		using HttpClient client = host.GetTestClient();
		ContentId contentId = ContentId.FromBlobIdentifier(BlobId.FromBlob(new byte[] { 1, 2, 3 }));
		using (HttpResponseMessage put = await client.PutAsync(new Uri($"api/v1/content-id/{s_namespace}/{contentId}/update/{s_hash}/1/1", UriKind.Relative), null))
		{
			await put.EnsureSuccessStatusCodeWithMessageAsync();
		}
		IContentIdStore store = host.Services.GetRequiredService<IContentIdStore>();
		ContentIdMapping[] candidates = await store.GetContentIdMappingsAsync(s_namespace, contentId).ToArrayAsync();
		Assert.AreEqual(1, candidates.Length);
		Assert.AreEqual(1, candidates[0].Weight);
		CollectionAssert.AreEqual(new[] { s_hash }, candidates[0].ReferencedBlobs);
		using (HttpResponseMessage missing = await client.GetAsync(new Uri($"api/v1/content-id/{s_namespace}/{contentId}", UriKind.Relative)))
		{
			Assert.AreEqual(HttpStatusCode.NotFound, missing.StatusCode);
		}
		IBlobService blobs = host.Services.GetRequiredService<IBlobService>();
		await blobs.PutObjectAsync(s_namespace, s_payload.GetView().ToArray(), s_hash);
		using (HttpResponseMessage resolved = await client.GetAsync(new Uri($"api/v1/content-id/{s_namespace}/{contentId}", UriKind.Relative)))
		{
			await resolved.EnsureSuccessStatusCodeWithMessageAsync();
			ResolvedContentIdResponse? result = await resolved.Content.ReadFromJsonAsync<ResolvedContentIdResponse>();
			Assert.IsNotNull(result);
			CollectionAssert.AreEqual(new[] { s_hash }, result.Blobs);
		}
		using (HttpResponseMessage compressed = await client.GetAsync(new Uri($"api/v1/compressed-blobs/{s_namespace}/{contentId}", UriKind.Relative)))
		{
			await compressed.EnsureSuccessStatusCodeWithMessageAsync();
			CollectionAssert.AreEqual(s_payload.GetView().ToArray(), await compressed.Content.ReadAsByteArrayAsync());
		}
		// An unmapped raw blob is a valid compressed-endpoint fallback, but is not a content-ID mapping.
		using (HttpResponseMessage rawMapping = await client.GetAsync(new Uri($"api/v1/content-id/{s_namespace}/{s_hash}", UriKind.Relative)))
		{
			Assert.AreEqual(HttpStatusCode.NotFound, rawMapping.StatusCode);
		}
		using (HttpResponseMessage raw = await client.GetAsync(new Uri($"api/v1/compressed-blobs/{s_namespace}/{s_hash}", UriKind.Relative)))
		{
			await raw.EnsureSuccessStatusCodeWithMessageAsync();
			CollectionAssert.AreEqual(s_payload.GetView().ToArray(), await raw.Content.ReadAsByteArrayAsync());
		}
	}

	[TestMethod]
	[DataRow(5L, true)]
	[DataRow(50L, false)]
	[DataRow(0L, false)]
	[DataRow(2147483648L, false)]
	public async Task GalileoRanksPersistedDataStoreWeightsAsync(long compressedSize, bool chooseDataStore)
	{
		IHost host = await StartHostAsync();
		DataStoreContentIdStore datastore = ActivatorUtilities.CreateInstance<DataStoreContentIdStore>(host.Services);
		ContentId contentId = ContentId.FromBlobIdentifier(BlobId.FromBlob(new byte[] { 4, 5, 6 }));
		BlobId scyllaBlob = BlobId.FromBlob(new byte[] { 7, 8, 9 });
		await datastore.PutAsync(s_namespace, contentId, new[] { s_hash }, (ulong)compressedSize, 100);
		ContentIdMapping stored = (await datastore.GetContentIdMappingsAsync(s_namespace, contentId).ToArrayAsync()).Single();
		Assert.AreEqual(compressedSize <= 0 || compressedSize > Int32.MaxValue ? Int32.MaxValue : (int)compressedSize, stored.Weight);
		Mock<IContentIdStore> scylla = new();
		scylla.Setup(store => store.GetContentIdMappingsAsync(s_namespace, contentId, It.IsAny<CancellationToken>()))
			.Returns(new[] { new ContentIdMapping(10, new[] { scyllaBlob }) }.ToAsyncEnumerable());
		Mock<IBlobService> blobs = new();
		blobs.Setup(store => store.ExistsAsync(s_namespace, It.IsAny<BlobId>(), null, false, It.IsAny<CancellationToken>())).ReturnsAsync(true);
		GalileoContentIdStore combined = new(scylla.Object, datastore,
			Mock.Of<IOptionsMonitor<GalileoSettings>>(settings => settings.CurrentValue == new GalileoSettings { Repair = false, WriteOnly = false }),
			host.Services.GetRequiredService<ILogger<GalileoContentIdStore>>(), host.Services.GetRequiredService<GalileoRepairTelemetry>());
		ContentIdResolver resolver = new(combined, blobs.Object);

		CollectionAssert.AreEqual(new[] { chooseDataStore ? s_hash : scyllaBlob }, await resolver.ResolveAsync(s_namespace, contentId, mustBeContentId: true));
	}

	private async Task<IHost> StartHostAsync(Action<IServiceCollection>? configure = null)
	{
		IConfiguration configuration = new ConfigurationBuilder()
			.AddJsonFile("appsettings.Testing.json")
			.AddInMemoryCollection(new Dictionary<string, string?>
			{
				["UnrealCloudDDC:ReferencesDbImplementation"] = "DataStore",
				["UnrealCloudDDC:ContentIdStoreImplementation"] = "Memory",
				["UnrealCloudDDC:BlobIndexImplementation"] = "Memory",
				["UnrealCloudDDC:ReplicationLogWriterImplementation"] = "Memory",
				["UnrealCloudDDC:StorageImplementations:0"] = "Memory",
				["UnrealCloudDDC:DataStoreImplementation"] = "Filesystem",
				["DataStore:RootDir"] = _root,
				["DataStore:Enabled"] = "true",
				["DataStore:BlockPartitions:Enabled"] = "true",
				["DataStore:BlockPartitions:PendingEntries"] = "1",
				["DataStore:RebuildCron"] = "0 0 30 2 *",
				["PayloadBuffering:FilesystemTempPayloadRoot"] = Path.Combine(_root, "temp-payloads"),
				["CacheRef:Enabled"] = "false",
				["S3:BucketName"] = "tests-admission",
				["S3:SiteBucketsPerStoragePool:default:test"] = "tests-admission",
			}).Build();
		Serilog.Core.Logger logger = new LoggerConfiguration().ReadFrom.Configuration(configuration).CreateLogger();
		IHost host = TrackHost(new HostBuilder().ConfigureWebHost(web => web.UseTestServer()
			.UseConfiguration(configuration).UseEnvironment("Testing")
			.ConfigureServices(services => services.AddSerilog(logger, dispose: true))
			.UseStartup<JupiterStartup>()
			.ConfigureTestServices(services =>
			{
				services.AddSingleton<IDataStoreObjectStore>(_objects);
				configure?.Invoke(services);
			})).Build());
		await host.StartAsync();
		return host;
	}

	private static DataStoreTable<DataStoreRefRecord> Table(IHost host) => host.Services.GetRequiredService<IDataStoreTableService>().GetLocalTableByType<DataStoreRefRecord>();

	private static async Task WarmPartitionAsync(IHost host) =>
		Assert.IsNull(await Table(host).FindAsync(Keyspace, s_bucket.ToString(), DataStoreRefRecord.GetPartitionKey(s_first)));

	private static async Task<BlockMaintenanceBudget.Lease> HoldMaintenanceAsync(BlockMaintenanceService maintenance)
	{
		using CancellationTokenSource timeout = new(TimeSpan.FromSeconds(5));
		return await maintenance.Budget.ReserveAsync(1, timeout.Token);
	}

	private static async Task<byte[][]> DurableRecordsAsync(IHost host)
	{
		IDataStoreTableLog log = host.Services.GetRequiredService<IDataStoreTableLogService>().GetLogFor(Keyspace, TableType.Ref, s_bucket.ToString());
		await log.FlushAsync();
		List<byte[]> records = new List<byte[]>();
		await foreach ((DataStoreSegmentId _, DataStorePartitionKey _, byte[] bytes) in log.GetEntriesAsync())
		{
			records.Add(bytes);
		}
		return records.ToArray();
	}

	private static async Task<HttpResponseMessage> PutAsync(HttpClient client, RefId key)
	{
		using ByteArrayContent content = new ByteArrayContent(s_payload.GetView().ToArray());
		content.Headers.ContentType = new MediaTypeHeaderValue(CustomMediaTypeNames.UnrealCompactBinary);
		using HttpRequestMessage request = new HttpRequestMessage(HttpMethod.Put, new Uri($"api/v1/refs/{s_namespace}/{s_bucket}/{key}", UriKind.Relative)) { Content = content };
		request.Headers.Add(CommonHeaders.HashHeaderName, s_hash.ToString());
		return await client.SendAsync(request);
	}

	private static async Task AssertBusyAsync(HttpResponseMessage response, string expectedDetail = "pending storage", bool prefix = false)
	{
		Assert.AreEqual(HttpStatusCode.ServiceUnavailable, response.StatusCode, await response.Content.ReadAsStringAsync());
		// Existing controller format declarations may select application/json for ProblemDetails.
		Assert.IsTrue(response.Content.Headers.ContentType?.MediaType is "application/problem+json" or "application/json");
		ProblemDetails? problem = await response.Content.ReadFromJsonAsync<ProblemDetails>();
		Assert.IsNotNull(problem);
		Assert.AreEqual(503, problem.Status);
		Assert.AreEqual("Service Unavailable", problem.Title);
		if (prefix)
		{
			StringAssert.StartsWith(problem.Detail, expectedDetail, StringComparison.Ordinal);
		}
		else
		{
			Assert.AreEqual(expectedDetail, problem.Detail);
		}
		Assert.IsNull(response.Headers.RetryAfter, "There is no reliable estimate of when maintenance will free capacity.");
	}

	private static async Task AssertReadAsync(HttpClient client, RefId key, HttpStatusCode expected)
	{
		using HttpResponseMessage response = await client.GetAsync(new Uri($"api/v1/refs/{s_namespace}/{s_bucket}/{key}.raw", UriKind.Relative));
		Assert.AreEqual(expected, response.StatusCode);
		if (expected == HttpStatusCode.OK)
		{
			CollectionAssert.AreEqual(s_payload.GetView().ToArray(), await response.Content.ReadAsByteArrayAsync());
		}
	}
}
