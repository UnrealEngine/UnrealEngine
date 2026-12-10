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
using Jupiter.Controllers;
using Jupiter.DataStore;
using Jupiter.FunctionalTests.Objects;
using Jupiter.FunctionalTests.Replication;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Jupiter.Implementation.Objects;
using Jupiter.Tests.Functional;
using Microsoft.AspNetCore.Authentication;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.TestHost;
using Microsoft.Extensions.Configuration;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry.Trace;
using Serilog;

namespace Jupiter.FunctionalTests.References;

[TestClass]
[DoNotParallelize]
public class ForcedDataStoreTests : FunctionalTestBase
{
	private static readonly NamespaceId s_namespace = new NamespaceId("forced-http");
	private static readonly BucketId s_bucket = new BucketId("bucket");
	private static readonly RefId s_key = RefId.FromName("key");
	private readonly string _root = Path.Combine(Path.GetTempPath(), "forced-datastore-" + Guid.NewGuid().ToString("N"));
	private readonly Mock<IReferencesStore> _scyllaRefs = new Mock<IReferencesStore>(MockBehavior.Strict);
	private readonly Mock<IContentIdStore> _scyllaCids = new Mock<IContentIdStore>(MockBehavior.Strict);
	private readonly Mock<IBlobIndex> _scyllaBlobs = new Mock<IBlobIndex>();
	private readonly Mock<IReplicationLog> _replication = new Mock<IReplicationLog>();
	private readonly Mock<ILastAccessTracker<LastAccessRecord>> _lastAccess = new Mock<ILastAccessTracker<LastAccessRecord>>();
	private readonly NamespacePolicy _policy = new NamespacePolicy { StoragePool = "forced-pool", AllowOverwritesOfRefs = false, OnDemandReplication = true };
	private IServiceProvider _services = null!;

	[TestCleanup]
	public async Task CleanupAsync()
	{
		await CleanupHostsAsync();
		if (Directory.Exists(_root))
		{
			Directory.Delete(_root, recursive: true);
		}
	}

	[TestMethod]
	public async Task UploadFinalizeReadDeleteUsesDataStoreMetadataAsync()
	{
		using HttpClient client = await StartAsync();
		byte[] bytes = new byte[] { 1, 2, 3, 4 };
		BlobId blob = BlobId.FromBlob(bytes);
		CbObject payload = CbObject.Build(writer => writer.WriteBinaryAttachment("attachment", blob.AsIoHash()));
		BlobId hash = BlobId.FromBlob(payload.GetView().ToArray());
		string path = $"api/v1/refs/{s_namespace}/{s_bucket}/{s_key}";
		using (HttpResponseMessage put = await SendAsync(client, HttpMethod.Put, path, payload.GetView().ToArray(), CustomMediaTypeNames.UnrealCompactBinary, hash))
		{
			Assert.AreEqual(HttpStatusCode.OK, put.StatusCode);
			PutObjectResponse? response = await put.Content.ReadFromJsonAsync<PutObjectResponse>();
			Assert.IsNotNull(response);
			CollectionAssert.Contains(response.Needs.Select(need => need.ToString()).ToArray(), blob.ToString());
		}
		using (HttpResponseMessage head = await SendAsync(client, HttpMethod.Head, path))
		{
			Assert.AreEqual(HttpStatusCode.NotFound, head.StatusCode);
		}
		using (HttpResponseMessage upload = await SendAsync(client, HttpMethod.Put, path + "/blobs/" + blob, bytes))
		{
			Assert.AreEqual(HttpStatusCode.OK, upload.StatusCode);
		}
		Assert.IsTrue(await _services.GetRequiredService<FileSystemStore>().ExistsAsync(s_namespace, blob, forceCheck: true, cancellationToken: default));
		using (HttpResponseMessage finalize = await SendAsync(client, HttpMethod.Post, path + "/finalize/" + hash))
		{
			Assert.AreEqual(HttpStatusCode.OK, finalize.StatusCode);
		}
		foreach (string suffix in new[] { ".uecb", "/metadata", "/references" })
		{
			using HttpResponseMessage get = await SendAsync(client, HttpMethod.Get, path + suffix);
			Assert.AreEqual(HttpStatusCode.OK, get.StatusCode);
			if (suffix == ".uecb")
			{
				CollectionAssert.AreEqual(payload.GetView().ToArray(), await get.Content.ReadAsByteArrayAsync());
			}
		}
		using (HttpResponseMessage head = await SendAsync(client, HttpMethod.Head, path))
		{
			Assert.AreEqual(HttpStatusCode.OK, head.StatusCode);
		}
		using (HttpResponseMessage get = await SendAsync(client, HttpMethod.Get, path + "/blobs/" + blob))
		{
			Assert.AreEqual(HttpStatusCode.OK, get.StatusCode);
			CollectionAssert.AreEqual(bytes, await get.Content.ReadAsByteArrayAsync());
		}
		using (HttpResponseMessage exists = await SendAsync(client, HttpMethod.Get, $"api/v1/refs/{s_namespace}/exists?names={s_bucket}.{s_key}"))
		{
			Assert.AreEqual(HttpStatusCode.OK, exists.StatusCode);
			ExistCheckMultipleRefsResponse? response = await exists.Content.ReadFromJsonAsync<ExistCheckMultipleRefsResponse>();
			Assert.IsNotNull(response);
			Assert.IsEmpty(response.Missing);
		}
		using (HttpResponseMessage delete = await SendAsync(client, HttpMethod.Delete, path))
		{
			Assert.AreEqual(HttpStatusCode.OK, delete.StatusCode);
		}
		using (HttpResponseMessage missing = await SendAsync(client, HttpMethod.Get, path + ".uecb"))
		{
			Assert.AreEqual(HttpStatusCode.NotFound, missing.StatusCode);
		}
		using (HttpResponseMessage delete = await SendAsync(client, HttpMethod.Delete, $"api/v1/blobs/{s_namespace}/{blob}"))
		{
			Assert.AreEqual(HttpStatusCode.NoContent, delete.StatusCode);
		}
		Assert.IsFalse(await _services.GetRequiredService<FileSystemStore>().ExistsAsync(s_namespace, blob, forceCheck: true, cancellationToken: default));
		AssertRouting();
	}

	[TestMethod]
	public async Task WarmScyllaRefCannotMaskForcedMissOrBeReplacedByForcedWriteAsync()
	{
		using HttpClient client = await StartAsync();
		CbObject scyllaPayload = CbObject.Build(writer => writer.WriteString("source", "scylla"));
		BlobId scyllaHash = BlobId.FromBlob(scyllaPayload.GetView().ToArray());
		RefRecord scylla = new RefRecord(s_namespace, s_bucket, s_key, DateTime.UtcNow, scyllaPayload.GetView().ToArray(), scyllaHash, true);
		_scyllaRefs.Setup(store => store.TryGetAsync(s_namespace, s_bucket, s_key, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>())).ReturnsAsync(scylla);
		string path = $"api/v1/refs/{s_namespace}/{s_bucket}/{s_key}.uecb";
		using (HttpResponseMessage normal = await SendAsync(client, HttpMethod.Get, path, force: null))
		{
			Assert.AreEqual(HttpStatusCode.OK, normal.StatusCode);
			CollectionAssert.AreEqual(scyllaPayload.GetView().ToArray(), await normal.Content.ReadAsByteArrayAsync());
		}
		_scyllaRefs.Invocations.Clear();
		using (HttpResponseMessage missing = await SendAsync(client, HttpMethod.Get, path))
		{
			Assert.AreEqual(HttpStatusCode.NotFound, missing.StatusCode);
		}
		CbObject datastorePayload = CbObject.Build(writer => writer.WriteString("source", "datastore"));
		BlobId hash = BlobId.FromBlob(datastorePayload.GetView().ToArray());
		using (HttpResponseMessage put = await SendAsync(client, HttpMethod.Put, path, datastorePayload.GetView().ToArray(), CustomMediaTypeNames.UnrealCompactBinary, hash))
		{
			Assert.AreEqual(HttpStatusCode.OK, put.StatusCode);
		}
		using (HttpResponseMessage forced = await SendAsync(client, HttpMethod.Get, path))
		{
			Assert.AreEqual(HttpStatusCode.OK, forced.StatusCode);
			CollectionAssert.AreEqual(datastorePayload.GetView().ToArray(), await forced.Content.ReadAsByteArrayAsync());
		}
		AssertRouting();
		using (HttpResponseMessage normal = await SendAsync(client, HttpMethod.Get, path, force: "false"))
		{
			Assert.AreEqual(HttpStatusCode.OK, normal.StatusCode);
			CollectionAssert.AreEqual(scyllaPayload.GetView().ToArray(), await normal.Content.ReadAsByteArrayAsync());
		}
		_scyllaRefs.VerifyNoOtherCalls();
		await Task.WhenAll(Enumerable.Range(0, 16).Select(async index =>
		{
			bool forced = index % 2 == 0;
			using HttpResponseMessage response = await SendAsync(client, HttpMethod.Get, path, force: forced ? "true" : "false");
			Assert.AreEqual(HttpStatusCode.OK, response.StatusCode);
			CollectionAssert.AreEqual((forced ? datastorePayload : scyllaPayload).GetView().ToArray(), await response.Content.ReadAsByteArrayAsync());
		}));
		_scyllaRefs.VerifyNoOtherCalls();
	}

	[TestMethod]
	[DataRow("ReadObject", "GET")]
	[DataRow("WriteObject", "PUT")]
	[DataRow("DeleteObject", "DELETE")]
	public async Task HeaderDoesNotGrantObjectPermissionsAsync(string denied, string method)
	{
		using HttpClient client = await StartAsync();
		_policy.Acls[0].Actions.Remove(Enum.Parse<JupiterAclAction>(denied));
		BlobId hash = BlobId.FromBlob(new byte[] { 1 });
		using HttpResponseMessage response = await SendAsync(client, new HttpMethod(method), $"api/v1/blobs/{s_namespace}/{hash}", new byte[] { 1 });
		Assert.AreEqual(HttpStatusCode.Forbidden, response.StatusCode);
		AssertRouting();
	}

	[TestMethod]
	[DataRow("true")]
	[DataRow("not-a-boolean")]
	public async Task NonDataStoreBackendIgnoresHeaderAsync(string header)
	{
		using HttpClient client = await StartAsync(supported: false);
		using HttpResponseMessage response = await SendAsync(client, HttpMethod.Get, $"api/v1/refs/{s_namespace}/{s_bucket}/{s_key}", force: header);
		Assert.AreEqual(HttpStatusCode.NotFound, response.StatusCode);
		AssertRouting();
	}

	[TestMethod]
	public async Task CidAndCompressedBlobRoutesUseOnlyDataStoreAsync()
	{
		using HttpClient client = await StartAsync();
		byte[] compressed = await File.ReadAllBytesAsync("ContentId/Payloads/05d7c699a2668efdecbe48f10db0d621d736f449.uecomp");
		ContentId cid = new ContentId("05d7c699a2668efdecbe48f10db0d621d736f449");
		string path = $"api/v1/compressed-blobs/{s_namespace}/{cid}";
		using (HttpResponseMessage put = await SendAsync(client, HttpMethod.Put, path, compressed, CustomMediaTypeNames.UnrealCompressedBuffer))
		{
			Assert.AreEqual(HttpStatusCode.OK, put.StatusCode);
		}
		using (HttpResponseMessage get = await SendAsync(client, HttpMethod.Get, path))
		{
			Assert.AreEqual(HttpStatusCode.OK, get.StatusCode);
			CollectionAssert.AreEqual(compressed, await get.Content.ReadAsByteArrayAsync());
		}
		using (HttpResponseMessage head = await SendAsync(client, HttpMethod.Head, path))
		{
			Assert.AreEqual(HttpStatusCode.OK, head.StatusCode);
		}
		using (HttpResponseMessage exists = await SendAsync(client, HttpMethod.Post, $"api/v1/compressed-blobs/{s_namespace}/exists?id={cid}"))
		{
			Assert.AreEqual(HttpStatusCode.OK, exists.StatusCode);
			ExistCheckMultipleContentIdResponse? response = await exists.Content.ReadFromJsonAsync<ExistCheckMultipleContentIdResponse>();
			Assert.IsNotNull(response);
			Assert.IsEmpty(response.Needs);
		}
		using (HttpResponseMessage mapping = await SendAsync(client, HttpMethod.Get, $"api/v1/content-id/{s_namespace}/{cid}"))
		{
			Assert.AreEqual(HttpStatusCode.OK, mapping.StatusCode);
		}
		BlobId compressedHash = BlobId.FromBlob(compressed);
		ContentId additional = ContentId.FromBlobIdentifier(BlobId.FromBlob(new byte[] { 9 }));
		using (HttpResponseMessage update = await SendAsync(client, HttpMethod.Put, $"api/v1/content-id/{s_namespace}/{additional}/update/{compressedHash}/{compressed.Length}/100"))
		{
			Assert.AreEqual(HttpStatusCode.OK, update.StatusCode);
		}
		using (HttpResponseMessage mapping = await SendAsync(client, HttpMethod.Get, $"api/v1/content-id/{s_namespace}/{additional}"))
		{
			Assert.AreEqual(HttpStatusCode.OK, mapping.StatusCode);
			ResolvedContentIdResponse? response = await mapping.Content.ReadFromJsonAsync<ResolvedContentIdResponse>();
			Assert.IsNotNull(response);
			CollectionAssert.AreEqual(new[] { compressedHash }, response.Blobs);
		}
		AssertRouting();
	}

	private async Task<HttpClient> StartAsync(bool supported = true)
	{
		_policy.Acls.Add(new AclEntry { Claims = new List<string> { "role=both" }, Actions = new List<JupiterAclAction> { JupiterAclAction.ReadObject, JupiterAclAction.WriteObject, JupiterAclAction.DeleteObject } });
		Dictionary<string, string?> settings = new Dictionary<string, string?>
		{
			["UnrealCloudDDC:ReferencesDbImplementation"] = "Galileo",
			["UnrealCloudDDC:ContentIdStoreImplementation"] = "Galileo",
			["UnrealCloudDDC:BlobIndexImplementation"] = "Galileo",
			["UnrealCloudDDC:StorageImplementations:0"] = "Memory",
			["UnrealCloudDDC:StorageImplementations:1"] = "FileSystem",
			["UnrealCloudDDC:DataStoreImplementation"] = "Filesystem",
			["UnrealCloudDDC:EventImplementation"] = "Local",
			["Galileo:WriteOnly"] = "true", ["Galileo:Repair"] = "true",
			["Filesystem:RootDir"] = Path.Combine(_root, "blobs"),
			["DataStore:Enabled"] = "true", ["DataStore:RootDir"] = Path.Combine(_root, "tables"),
			["DataStore:RefMergeWritesEnabled"] = "true",
			["DataStore:RebuildCron"] = "0 0 30 2 *",
			["DataStore:BlockPartitions:Enabled"] = "true",
			["DataStore:BlockPartitions:PayloadPaging:Enabled"] = "true",
			["DataStore:BlockPartitions:PayloadPaging:RootDir"] = Path.Combine(_root, "pages"),
			["PayloadBuffering:FilesystemTempPayloadRoot"] = Path.Combine(_root, "buffers"),
			["CacheRef:Enabled"] = "true", ["CacheContentId:Enabled"] = "true",
			["Redis:Enabled"] = "false",
		};
		IConfiguration configuration = new ConfigurationBuilder().AddJsonFile("appsettings.Testing.json").AddInMemoryCollection(settings).Build();
		IHost host = TrackHost(new HostBuilder().ConfigureWebHost(web => web.UseTestServer()
			.UseConfiguration(configuration).UseEnvironment("Testing")
			.ConfigureServices(services => services.AddSerilog((_, logger) => logger.ReadFrom.Configuration(configuration)))
			.UseStartup<JupiterStartup>().ConfigureTestServices(services =>
			{
				services.AddSingleton<IDataStoreObjectStore>(new InMemoryDataStoreObjectStore());
				services.AddSingleton(Mock.Of<INamespacePolicyResolver>(p => p.GetPoliciesForNs(It.IsAny<NamespaceId>()) == _policy));
				services.AddSingleton(_replication.Object);
				services.AddSingleton(_lastAccess.Object);
				services.AddSingleton<DataStoreReferencesStore>();
				services.AddSingleton<DataStoreContentIdStore>();
				services.AddSingleton<DataStoreBlobIndex>();
				services.AddSingleton<IReferencesStore>(p => new GalileoReferencesStore(
					new MemoryCachedReferencesStore(_scyllaRefs.Object, p.GetRequiredService<IOptionsMonitor<MemoryCacheReferencesSettings>>(), p.GetRequiredService<Tracer>(), p.GetRequiredService<DataStoreRequestPolicy>()),
					p.GetRequiredService<DataStoreReferencesStore>(), p.GetRequiredService<IOptionsMonitor<GalileoSettings>>(),
					p.GetRequiredService<ILogger<GalileoReferencesStore>>(), p.GetRequiredService<GalileoRepairTelemetry>(), requestPolicy: p.GetRequiredService<DataStoreRequestPolicy>()));
				services.AddSingleton<IContentIdStore>(p => new GalileoContentIdStore(
					new MemoryCachedContentIdStore(_scyllaCids.Object, p.GetRequiredService<IOptionsMonitor<MemoryCacheContentIdSettings>>(), p.GetRequiredService<DataStoreRequestPolicy>()),
					p.GetRequiredService<DataStoreContentIdStore>(), p.GetRequiredService<IOptionsMonitor<GalileoSettings>>(),
					p.GetRequiredService<ILogger<GalileoContentIdStore>>(), p.GetRequiredService<GalileoRepairTelemetry>(), requestPolicy: p.GetRequiredService<DataStoreRequestPolicy>()));
				services.AddSingleton<IBlobIndex>(p => new GalileoBlobIndex(_scyllaBlobs.Object, p.GetRequiredService<DataStoreBlobIndex>(),
					p.GetRequiredService<IOptionsMonitor<GalileoSettings>>(), p.GetRequiredService<ILogger<GalileoBlobIndex>>(),
					p.GetRequiredService<GalileoRepairTelemetry>(), requestPolicy: p.GetRequiredService<DataStoreRequestPolicy>()));
				if (!supported)
				{
					services.AddSingleton<IReferencesStore, MemoryReferencesStore>();
				}

				services.Configure<AuthSettings>(auth =>
				{
					auth.UseLegacyConfiguration = true;
					auth.Acls.Clear();
					auth.Policies.Clear();
				});
				services.AddAuthentication(options =>
				{
					options.DefaultAuthenticateScheme = "forced-test";
					options.DefaultChallengeScheme = "forced-test";
					options.DefaultForbidScheme = "forced-test";
				}).AddScheme<AuthenticationSchemeOptions, RemoteDataStoreAuthenticationHandler>("forced-test", _ => { });
			})).Build());
		await host.StartAsync();
		_services = host.Services;
		_services.GetRequiredService<IOptionsMonitor<AuthSettings>>().CurrentValue.Enabled = true;
		HttpClient client = host.GetTestClient();
		client.DefaultRequestHeaders.Authorization = new AuthenticationHeaderValue("Bearer", "both");
		return client;
	}

	private static async Task<HttpResponseMessage> SendAsync(HttpClient client, HttpMethod method, string path, byte[]? bytes = null,
		string mediaType = "application/octet-stream", BlobId? hash = null, string? force = "true")
	{
		using HttpRequestMessage request = new HttpRequestMessage(method, path);
		if (force != null)
		{
			request.Headers.TryAddWithoutValidation(CommonHeaders.ForceDataStore, force);
		}
		if (bytes != null)
		{
			request.Content = new ByteArrayContent(bytes);
			request.Content.Headers.ContentType = new MediaTypeHeaderValue(mediaType);
		}
		if (hash != null)
		{
			request.Headers.Add(CommonHeaders.HashHeaderName, hash.ToString());
		}
		return await client.SendAsync(request);
	}

	private void AssertRouting()
	{
		_scyllaRefs.VerifyNoOtherCalls();
		_scyllaCids.VerifyNoOtherCalls();
		_scyllaBlobs.Verify(store => store.AddBlobToIndexAsync(It.IsAny<NamespaceId>(), It.IsAny<BlobId>(), It.IsAny<ulong>(), It.IsAny<string?>(), It.IsAny<CancellationToken>()), Times.Never);
		_scyllaBlobs.Verify(store => store.BlobExistsInRegionAsync(It.IsAny<NamespaceId>(), It.IsAny<BlobId>(), It.IsAny<string?>(), It.IsAny<CancellationToken>()), Times.Never);
		_scyllaBlobs.Verify(store => store.RemoveBlobFromAllRegionsAsync(It.IsAny<NamespaceId>(), It.IsAny<BlobId>(), It.IsAny<CancellationToken>()), Times.Never);
	}
}
