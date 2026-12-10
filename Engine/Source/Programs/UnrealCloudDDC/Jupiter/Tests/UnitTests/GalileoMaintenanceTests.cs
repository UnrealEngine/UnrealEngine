// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Threading;
using System.Threading.Tasks;
using Amazon.S3;
using Amazon.S3.Model;
using Jupiter.Common;
using Jupiter.Common.Implementation;
using Jupiter.Controllers;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Microsoft.AspNetCore.Http;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry.Trace;

namespace Jupiter.Tests.Unit;

[TestClass]
public class GalileoMaintenanceTests
{
	[TestMethod]
	[DataRow("ref", true, false)]
	[DataRow("ref", false, false)]
	[DataRow("ref", false, true)]
	[DataRow("blob", true, false)]
	[DataRow("blob", false, false)]
	[DataRow("blob", false, true)]
	[DataRow("s3", true, false)]
	[DataRow("s3", false, false)]
	[DataRow("s3", false, true)]
	[DataRow("s3", false, true, 403)]
	[DataRow("s3", false, true, 503)]
	public async Task GarbageCollectionUsesScyllaLivenessAndConfiguredDeletionAsync(string kind, bool exists, bool failure, int statusCode = 0)
	{
		NamespaceId ns = new("galileo-gc");
		BucketId bucket = new("bucket");
		RefId key = RefId.FromName("ref");
		BlobId child = BlobId.FromBlob([1]);
		BlobId parent = BlobId.FromBlob([2]);
		await using GalileoTelemetryCapture telemetry = new();
		using Meter meter = new("galileo-gc-tests");
		Tracer tracer = TracerProvider.Default.GetTracer("galileo-gc");
		Mock<IReferencesStore> scyllaRefs = new(MockBehavior.Strict);
		Mock<IReferencesStore> datastoreRefs = new(MockBehavior.Strict);
		Mock<IBlobIndex> scyllaIndex = new(MockBehavior.Strict);
		Mock<IBlobIndex> datastoreIndex = new(MockBehavior.Strict);
		Mock<IBlobService> blobs = new(MockBehavior.Strict);
		Mock<IAmazonS3> s3 = new(MockBehavior.Strict);
		IOptionsMonitor<GalileoSettings> settings = Monitor(new GalileoSettings { ReadFromDataStore = true });
		GalileoReferencesStore references = new(scyllaRefs.Object, datastoreRefs.Object, settings, NullLogger<GalileoReferencesStore>.Instance, telemetry.Telemetry, telemetry.Run);
		GalileoBlobIndex index = new(scyllaIndex.Object, datastoreIndex.Object, settings, NullLogger<GalileoBlobIndex>.Instance, telemetry.Telemetry, telemetry.Run);
		scyllaRefs.Setup(s => s.GetNamespacesAsync(CancellationToken.None)).Returns(new[] { ns }.ToAsyncEnumerable());
		BaseBlobReference reference = kind == "ref" ? new RefBlobReference(child, bucket, key) : new BlobToBlobReference(child, parent);
		scyllaIndex.Setup(s => s.GetBlobReferencesAsync(ns, child, It.IsAny<CancellationToken>())).Returns(new[] { reference }.ToAsyncEnumerable());
		scyllaIndex.Setup(s => s.RemoveReferencesAsync(ns, child, It.Is<List<BaseBlobReference>>(refs => refs.Count == 0), It.IsAny<CancellationToken>())).Returns(Task.CompletedTask);
		if (kind == "ref")
		{
			Moq.Language.Flow.ISetup<IReferencesStore, Task<RefRecord?>> read = scyllaRefs.Setup(s => s.TryGetAsync(ns, bucket, key, IReferencesStore.FieldFlags.None,
				IReferencesStore.OperationFlags.BypassCache | IReferencesStore.OperationFlags.ThrowOnIncompleteState, It.IsAny<CancellationToken>()));
			if (failure)
			{
				read.ThrowsAsync(new RemoteServiceException("Scylla unavailable"));
			}
			else
			{
				read.ReturnsAsync(exists ? new RefRecord(ns, bucket, key, DateTime.UtcNow, null, parent, true) : null);
			}
		}
		else if (kind == "blob")
		{
			Moq.Language.Flow.ISetup<IBlobIndex, Task<bool>> read = scyllaIndex.Setup(s => s.BlobExistsInRegionAsync(ns, parent, null, It.IsAny<CancellationToken>()));
			if (failure)
			{
				read.ThrowsAsync(new RemoteServiceException("Scylla unavailable"));
			}
			else
			{
				read.ReturnsAsync(exists);
			}
		}
		else
		{
			Moq.Language.Flow.ISetup<IAmazonS3, Task<GetObjectMetadataResponse>> read = s3.Setup(s => s.GetObjectMetadataAsync("bucket", parent.AsS3Key(), It.IsAny<CancellationToken>()));
			if (failure)
			{
				read.ThrowsAsync(statusCode == 0 ? new RemoteServiceException("S3 unavailable") : new AmazonS3Exception("S3 unavailable") { StatusCode = (HttpStatusCode)statusCode });
			}
			else if (exists)
			{
				read.ReturnsAsync(new GetObjectMetadataResponse());
			}
			else
			{
				read.ThrowsAsync(new AmazonS3Exception("Missing parent") { StatusCode = HttpStatusCode.NotFound });
			}
		}
		blobs.Setup(s => s.ListObjectsAsync(ns, It.IsAny<CancellationToken>())).Returns(new[] { (child, DateTime.UtcNow.AddDays(-1)) }.ToAsyncEnumerable());
		blobs.Setup(s => s.DeleteObjectAsync(It.Is<List<NamespaceId>>(namespaces => namespaces.SequenceEqual(new[] { ns })), child, It.IsAny<CancellationToken>())).Returns(Task.CompletedTask);
		NamespacePolicy policy = new() { UseBlobIndexForExists = kind != "s3", UseBlobIndexForSlowExists = true, OnDemandReplication = false };
		ServiceCollection services = new();
		services.AddLogging();
		services.AddSingleton(meter);
		services.AddSingleton(tracer);
		services.AddSingleton<IReferencesStore>(references);
		services.AddSingleton<IBlobIndex>(index);
		services.AddSingleton<IBlobService>(blobs.Object);
		services.AddSingleton(Monitor(new UnrealCloudDDCSettings { StorageImplementations = [kind == "s3" ? "S3" : "Memory"] }));
		services.AddSingleton(Monitor(new JupiterSettings { CurrentSite = "local" }));
		services.AddSingleton(Monitor(new GCSettings { OrphanGCMaxParallelOperations = 1, AllowBlockMetadataCleanup = false }));
		services.AddSingleton(Mock.Of<INamespacePolicyResolver>(p => p.GetPoliciesForNs(ns) == policy));
		services.AddSingleton(Mock.Of<ILeaderElection>(l => l.IsThisInstanceLeader() == true));
		services.AddSingleton(Mock.Of<IBlockStore>());
		services.AddSingleton(Mock.Of<IReferenceResolver>());
		services.AddSingleton(Mock.Of<IReplicationLog>());
		services.AddSingleton(Mock.Of<ILastAccessTracker<LastAccessRecord>>());
		services.AddSingleton(Mock.Of<IPeerStatusService>());
		services.AddSingleton(Mock.Of<IHttpClientFactory>());
		services.AddSingleton(Mock.Of<IServiceCredentials>());
		services.AddSingleton(Mock.Of<IHttpContextAccessor>());
		services.AddSingleton(Mock.Of<IRequestHelper>());
		services.AddSingleton(new RequestTiming());
		services.AddSingleton(new MemoryBlobStore());
		services.AddSingleton(s3.Object);
		services.AddSingleton(Monitor(new S3Settings { BucketName = "bucket", UseBlobIndexForExistsCheck = true }));
		services.AddSingleton<S3StorageBackendFactory>();
		services.AddSingleton<AmazonS3Store>();
		services.AddSingleton(new BufferedPayloadFactory(Monitor(new BufferedPayloadOptions()), tracer, NullLogger<BufferedPayloadFactory>.Instance));
		await using ServiceProvider provider = services.BuildServiceProvider();
		OrphanBlobCleanupRefs cleanup = JupiterStartup.CreateOrphanBlobCleanup(provider);

		ulong deleted = await cleanup.CleanupAsync(CancellationToken.None);

		Assert.AreEqual(!exists && !failure ? 1UL : 0UL, deleted);
		blobs.Verify(s => s.DeleteObjectAsync(It.Is<List<NamespaceId>>(namespaces => namespaces.SequenceEqual(new[] { ns })), child, It.IsAny<CancellationToken>()), Times.Exactly((int)deleted));
		datastoreRefs.VerifyNoOtherCalls();
		datastoreIndex.VerifyNoOtherCalls();
		if (kind == "s3")
		{
			s3.Verify(s => s.GetObjectMetadataAsync("bucket", parent.AsS3Key(), It.IsAny<CancellationToken>()), Times.Once);
		}
		Assert.AreEqual(0, telemetry.ScheduledCount);
	}

	[TestMethod]
	[DataRow(true)]
	[DataRow(false)]
	[DataRow(true, 403)]
	[DataRow(true, 503)]
	[DataRow(false, 403)]
	[DataRow(false, 503)]
	public async Task ContentIdRepairChecksPhysicalS3PresenceAsync(bool retainedMapping, int statusCode = 0)
	{
		NamespaceId ns = new("galileo-cid");
		BlobId missing = BlobId.FromBlob([1]);
		BlobId available = BlobId.FromBlob([2]);
		ContentId cid = ContentId.FromBlobIdentifier(missing);
		ContentIdMapping retained = new(1, [missing]);
		ContentIdMapping replacement = new(10, [available]);
		await using GalileoTelemetryCapture telemetry = new();
		using Meter meter = new("galileo-cid-tests");
		Tracer tracer = TracerProvider.Default.GetTracer("galileo-cid");
		Mock<IContentIdStore> scylla = new(MockBehavior.Strict);
		Mock<IContentIdStore> datastore = new(MockBehavior.Strict);
		Mock<IBlobIndex> index = new(MockBehavior.Strict);
		Mock<IAmazonS3> s3 = new(MockBehavior.Strict);
		scylla.Setup(s => s.GetContentIdMappingsAsync(ns, cid, It.IsAny<CancellationToken>())).Returns(new[] { retained, replacement }.ToAsyncEnumerable());
		datastore.Setup(s => s.GetContentIdMappingsAsync(ns, cid, It.IsAny<CancellationToken>())).Returns((retainedMapping ? new[] { retained } : Array.Empty<ContentIdMapping>()).ToAsyncEnumerable());
		if (statusCode == 0)
		{
			datastore.Setup(s => s.PutAsync(ns, cid, It.Is<BlobId[]>(ids => ids.SequenceEqual(new[] { available })), 10, 0, CancellationToken.None)).Returns(Task.CompletedTask);
		}
		// The index lies in both directions: the retained representation is gone and the replacement exists.
		index.Setup(s => s.BlobExistsInRegionAsync(ns, missing, null, It.IsAny<CancellationToken>())).ReturnsAsync(true);
		index.Setup(s => s.BlobExistsInRegionAsync(ns, available, null, It.IsAny<CancellationToken>())).ReturnsAsync(false);
		s3.Setup(s => s.GetObjectMetadataAsync("bucket", missing.AsS3Key(), It.IsAny<CancellationToken>())).ThrowsAsync(new AmazonS3Exception("Missing representation") { StatusCode = statusCode == 0 ? HttpStatusCode.NotFound : (HttpStatusCode)statusCode });
		s3.Setup(s => s.GetObjectMetadataAsync("bucket", available.AsS3Key(), It.IsAny<CancellationToken>())).ReturnsAsync(new GetObjectMetadataResponse());
		NamespacePolicy policy = new() { UseBlobIndexForExists = true, UseBlobIndexForSlowExists = true };
		ServiceCollection services = new();
		services.AddLogging();
		services.AddSingleton(meter);
		services.AddSingleton(tracer);
		services.AddSingleton(index.Object);
		services.AddSingleton(s3.Object);
		services.AddSingleton(Monitor(new UnrealCloudDDCSettings { StorageImplementations = ["S3"] }));
		services.AddSingleton(Monitor(new JupiterSettings { CurrentSite = "local" }));
		services.AddSingleton(Monitor(new S3Settings { BucketName = "bucket", UseBlobIndexForExistsCheck = true }));
		services.AddSingleton(Mock.Of<INamespacePolicyResolver>(p => p.GetPoliciesForNs(ns) == policy));
		services.AddSingleton(Mock.Of<IReplicationLog>());
		services.AddSingleton(Mock.Of<IPeerStatusService>());
		services.AddSingleton(Mock.Of<IHttpClientFactory>());
		services.AddSingleton(Mock.Of<IServiceCredentials>());
		services.AddSingleton(Mock.Of<IHttpContextAccessor>());
		services.AddSingleton(Mock.Of<IRequestHelper>());
		services.AddSingleton(new RequestTiming());
		services.AddSingleton(new BufferedPayloadFactory(Monitor(new BufferedPayloadOptions()), tracer, NullLogger<BufferedPayloadFactory>.Instance));
		services.AddSingleton<S3StorageBackendFactory>();
		services.AddSingleton<AmazonS3Store>();
		await using ServiceProvider provider = services.BuildServiceProvider();
		BlobService blobs = ActivatorUtilities.CreateInstance<BlobService>(provider);
		Mock<ILogger<GalileoContentIdStore>> logger = new();
		GalileoContentIdStore store = new(scylla.Object, datastore.Object, Monitor(new GalileoSettings { ReadFromDataStore = true }), logger.Object, telemetry.Telemetry, telemetry.Run, blobService: new Lazy<IBlobService>(() => blobs));

		CollectionAssert.AreEqual(retainedMapping ? new[] { retained } : Array.Empty<ContentIdMapping>(), await store.GetContentIdMappingsAsync(ns, cid).ToArrayAsync());
		await telemetry.DrainAsync();

		datastore.VerifyAll();
		s3.Verify(s => s.GetObjectMetadataAsync("bucket", available.AsS3Key(), It.IsAny<CancellationToken>()), Times.Exactly(statusCode == 0 ? 1 : 0));
		index.VerifyNoOtherCalls();
		if (statusCode == 0)
		{
			telemetry.AssertCounts("cid", ns.ToString(), 1, 1, 1, 0);
		}
		else
		{
			datastore.Verify(s => s.PutAsync(It.IsAny<NamespaceId>(), It.IsAny<ContentId>(), It.IsAny<BlobId[]>(), It.IsAny<ulong>(), It.IsAny<ulong>(), It.IsAny<CancellationToken>()), Times.Never);
			logger.Verify(log => log.Log(LogLevel.Error, It.IsAny<EventId>(), It.IsAny<It.IsAnyType>(),
				It.Is<Exception>(error => error is RemoteServiceException && error.InnerException is AmazonS3Exception),
				It.IsAny<Func<It.IsAnyType, Exception?, string>>()), Times.Once);
			telemetry.AssertCounts("cid", ns.ToString(), retainedMapping ? 0 : 1, 0, 0, 0);
		}
	}

	private static IOptionsMonitor<T> Monitor<T>(T value) where T : class => Mock.Of<IOptionsMonitor<T>>(monitor => monitor.CurrentValue == value);
}
