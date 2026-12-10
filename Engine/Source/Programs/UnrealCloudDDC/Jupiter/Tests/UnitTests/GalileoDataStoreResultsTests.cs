// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Jupiter.Implementation.Objects;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry.Trace;

namespace Jupiter.Tests.Unit;

[TestClass]
public class GalileoDataStoreResultsTests
{
	private static readonly NamespaceId s_namespace = new NamespaceId("datastore-results");
	private static readonly BucketId s_bucket = new BucketId("bucket");
	private static readonly RefId s_ref = RefId.FromName("record");
	private static readonly BlobId s_scyllaBlob = BlobId.FromBlob([1]);
	private static readonly BlobId s_datastoreBlob = BlobId.FromBlob([2]);
	private static readonly ContentId s_cid = ContentId.FromBlobIdentifier(s_scyllaBlob);

	[TestMethod]
	[DataRow("missing", true)]
	[DataRow("different", true)]
	[DataRow("unfinalized", true)]
	[DataRow("matched", true)]
	[DataRow("missingScylla", true)]
	[DataRow("missing", false)]
	[DataRow("different", false)]
	public async Task RefReturnsDataStoreSnapshotAndRepairsFromScyllaAsync(string state, bool repair)
	{
		await using GalileoTelemetryCapture telemetry = new();
		Mock<IReferencesStore> scylla = new(MockBehavior.Strict);
		Mock<IReferencesStore> datastore = new(MockBehavior.Strict);
		RefRecord? source = state == "missingScylla" ? null : Record(s_scyllaBlob, true);
		RefRecord? result = state == "missing" ? null : Record(state == "different" ? s_datastoreBlob : s_scyllaBlob, state != "unfinalized");
		scylla.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>())).ReturnsAsync(source);
		datastore.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>())).ReturnsAsync(result);
		datastore.Setup(s => s.PutAsync(s_namespace, s_bucket, s_ref, s_scyllaBlob, It.Is<byte[]>(b => b.SequenceEqual(new byte[] { 3, 4 })), true, true, CancellationToken.None)).Returns(Task.CompletedTask);
		datastore.Setup(s => s.FinalizeAsync(s_namespace, s_bucket, s_ref, s_scyllaBlob, CancellationToken.None)).ReturnsAsync(RefWriteResult.Complete);
		GalileoReferencesStore store = new(scylla.Object, datastore.Object, Options(repair: repair), NullLogger<GalileoReferencesStore>.Instance, telemetry.Telemetry, telemetry.Run);

		Assert.AreSame(result, await store.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None));
		await telemetry.DrainAsync();
		bool shouldRepair = repair && state is "missing" or "different" or "unfinalized";
		telemetry.AssertCounts("ref", s_namespace.ToString(), state == "matched" ? 0 : 1, shouldRepair ? 1 : 0, shouldRepair ? 1 : 0, 0);
		scylla.Verify(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>()), Times.Once);
		scylla.VerifyNoOtherCalls();
	}

	[TestMethod]
	[DataRow(false, false)]
	[DataRow(true, false)]
	[DataRow(false, true)]
	[DataRow(true, true)]
	public async Task BlobReturnsDataStorePresenceAndRetainsRepairDirectionAsync(bool scyllaExists, bool datastoreExists)
	{
		await using GalileoTelemetryCapture telemetry = new();
		Mock<IBlobIndex> scylla = new(MockBehavior.Strict);
		Mock<IBlobIndex> datastore = new(MockBehavior.Strict);
		scylla.Setup(s => s.BlobExistsInRegionAsync(s_namespace, s_scyllaBlob, null, It.IsAny<CancellationToken>())).ReturnsAsync(scyllaExists);
		datastore.Setup(s => s.BlobExistsInRegionAsync(s_namespace, s_scyllaBlob, null, It.IsAny<CancellationToken>())).ReturnsAsync(datastoreExists);
		datastore.Setup(s => s.AddBlobToIndexAsync(s_namespace, s_scyllaBlob, 0, null, CancellationToken.None)).Returns(Task.CompletedTask);
		GalileoBlobIndex store = new(scylla.Object, datastore.Object, Options(writeOnly: true), NullLogger<GalileoBlobIndex>.Instance, telemetry.Telemetry, telemetry.Run);

		Assert.AreEqual(datastoreExists, await store.BlobExistsInRegionAsync(s_namespace, s_scyllaBlob));
		await telemetry.DrainAsync();
		int repairs = scyllaExists && !datastoreExists ? 1 : 0;
		telemetry.AssertCounts("blob", s_namespace.ToString(), scyllaExists == datastoreExists ? 0 : 1, repairs, repairs, 0);
		scylla.Verify(s => s.BlobExistsInRegionAsync(s_namespace, s_scyllaBlob, null, It.IsAny<CancellationToken>()), Times.Once);
		scylla.VerifyNoOtherCalls();
	}

	[TestMethod]
	public async Task RegionsReturnDataStoreDirectoryAsync()
	{
		await using GalileoTelemetryCapture telemetry = new();
		Mock<IBlobIndex> scylla = new(MockBehavior.Strict);
		Mock<IBlobIndex> datastore = new(MockBehavior.Strict);
		scylla.Setup(s => s.GetBlobRegionsAsync(s_namespace, s_scyllaBlob, It.IsAny<CancellationToken>())).ReturnsAsync(["local", "remote"]);
		datastore.Setup(s => s.GetBlobRegionsAsync(s_namespace, s_scyllaBlob, It.IsAny<CancellationToken>())).ReturnsAsync(["local"]);
		GalileoBlobIndex store = new(scylla.Object, datastore.Object, Options(), NullLogger<GalileoBlobIndex>.Instance, telemetry.Telemetry, telemetry.Run);

		CollectionAssert.AreEqual(new[] { "local" }, await store.GetBlobRegionsAsync(s_namespace, s_scyllaBlob));
		scylla.VerifyAll();
		datastore.VerifyAll();
		telemetry.AssertCounts("blob", s_namespace.ToString(), 0, 0, 0, 0);
	}

	[TestMethod]
	[DataRow(false, true, true)]
	[DataRow(true, true, true)]
	[DataRow(false, false, true)]
	[DataRow(false, true, false)]
	public async Task ContentIdReturnsOnlyDataStoreAndValidatesRepairCandidatesAsync(bool hasDataStoreMapping, bool available, bool repair)
	{
		await using GalileoTelemetryCapture telemetry = new();
		Mock<IContentIdStore> scylla = new(MockBehavior.Strict);
		Mock<IContentIdStore> datastore = new(MockBehavior.Strict);
		Mock<IBlobService> blobs = new(MockBehavior.Strict);
		BlobId missingBlob = BlobId.FromBlob([5]);
		ContentIdMapping[] candidates = [new(1, []), new(2, [missingBlob]), new(10, [s_scyllaBlob])];
		ContentIdMapping[] results = hasDataStoreMapping ? [new(20, [s_datastoreBlob])] : [];
		scylla.Setup(s => s.GetContentIdMappingsAsync(s_namespace, s_cid, It.IsAny<CancellationToken>())).Returns(candidates.ToAsyncEnumerable());
		datastore.Setup(s => s.GetContentIdMappingsAsync(s_namespace, s_cid, It.IsAny<CancellationToken>())).Returns(results.ToAsyncEnumerable());
		datastore.Setup(s => s.PutAsync(s_namespace, s_cid, It.Is<BlobId[]>(b => b.SequenceEqual(new[] { s_scyllaBlob })), 10, 0, CancellationToken.None)).Returns(Task.CompletedTask);
		blobs.Setup(s => s.ExistsInRootStoreAsync(s_namespace, missingBlob, CancellationToken.None)).ReturnsAsync(false);
		blobs.Setup(s => s.ExistsInRootStoreAsync(s_namespace, s_scyllaBlob, CancellationToken.None)).ReturnsAsync(available);
		GalileoContentIdStore store = new(scylla.Object, datastore.Object, Options(repair: repair, writeOnly: true), NullLogger<GalileoContentIdStore>.Instance, telemetry.Telemetry, telemetry.Run, blobService: new Lazy<IBlobService>(() => blobs.Object));

		CollectionAssert.AreEqual(results, await store.GetContentIdMappingsAsync(s_namespace, s_cid).ToArrayAsync());
		await telemetry.DrainAsync();
		int repairs = repair && available ? 1 : 0;
		telemetry.AssertCounts("cid", s_namespace.ToString(), 1, repairs, repairs, 0);
		datastore.Verify(s => s.PutAsync(s_namespace, s_cid, It.IsAny<BlobId[]>(), 10, 0, CancellationToken.None), Times.Exactly(repairs));
		scylla.Verify(s => s.GetContentIdMappingsAsync(s_namespace, s_cid, It.IsAny<CancellationToken>()), Times.Once);
		scylla.VerifyNoOtherCalls();
	}

	[TestMethod]
	public async Task ContentIdRepairValidationDoesNotDelayResponseAsync()
	{
		await using GalileoTelemetryCapture telemetry = new();
		Mock<IContentIdStore> scylla = new(MockBehavior.Strict);
		Mock<IContentIdStore> datastore = new(MockBehavior.Strict);
		Mock<IBlobService> blobs = new(MockBehavior.Strict);
		TaskCompletionSource<bool> available = new(TaskCreationOptions.RunContinuationsAsynchronously);
		ContentIdMapping source = new(10, [s_scyllaBlob]);
		scylla.Setup(s => s.GetContentIdMappingsAsync(s_namespace, s_cid, It.IsAny<CancellationToken>())).Returns(new[] { source }.ToAsyncEnumerable());
		datastore.Setup(s => s.GetContentIdMappingsAsync(s_namespace, s_cid, It.IsAny<CancellationToken>())).Returns(Array.Empty<ContentIdMapping>().ToAsyncEnumerable());
		datastore.Setup(s => s.PutAsync(s_namespace, s_cid, It.Is<BlobId[]>(b => b.SequenceEqual(new[] { s_scyllaBlob })), 10, 0, CancellationToken.None)).Returns(Task.CompletedTask);
		blobs.Setup(s => s.ExistsInRootStoreAsync(s_namespace, s_scyllaBlob, CancellationToken.None)).Returns(available.Task);
		GalileoContentIdStore store = new(scylla.Object, datastore.Object, Options(), NullLogger<GalileoContentIdStore>.Instance, telemetry.Telemetry, telemetry.Run, blobService: new Lazy<IBlobService>(() => blobs.Object));
		using CancellationTokenSource request = new();
		try
		{
			Assert.AreEqual(0, (await store.GetContentIdMappingsAsync(s_namespace, s_cid, request.Token).ToArrayAsync().AsTask().WaitAsync(TimeSpan.FromSeconds(10))).Length);
			source.Weight = 99;
			source.ReferencedBlobs[0] = s_datastoreBlob;
			await request.CancelAsync();
		}
		finally
		{
			available.TrySetResult(true);
		}
		await telemetry.DrainAsync();
		telemetry.AssertCounts("cid", s_namespace.ToString(), 1, 1, 1, 0);
		datastore.Verify(s => s.PutAsync(s_namespace, s_cid, It.Is<BlobId[]>(b => b.SequenceEqual(new[] { s_scyllaBlob })), 10, 0, CancellationToken.None), Times.Once);
	}

	[TestMethod]
	public async Task RefCacheSwitchesToDataStoreWithoutServingOrCachingScyllaResultsAsync()
	{
		await using GalileoTelemetryCapture telemetry = new();
		GalileoSettings settings = new() { Repair = false };
		Mock<IReferencesStore> scylla = new(MockBehavior.Strict);
		Mock<IReferencesStore> datastore = new(MockBehavior.Strict);
		RefRecord source = Record(s_scyllaBlob, true);
		RefRecord result = Record(s_datastoreBlob, true);
		scylla.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>())).ReturnsAsync(source);
		datastore.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>())).ReturnsAsync(result);
		GalileoReferencesStore store = new(scylla.Object, datastore.Object, Monitor(settings), NullLogger<GalileoReferencesStore>.Instance, telemetry.Telemetry, telemetry.Run);
		MemoryCachedReferencesStore cache = new(store, Monitor(new MemoryCacheReferencesSettings()), TracerProvider.Default.GetTracer("test"));
		Assert.AreEqual(s_scyllaBlob, (await ReadAsync())!.BlobIdentifier);
		settings.ReadFromDataStore = true;
		settings.WriteOnly = true;
		Assert.AreSame(result, await ReadAsync());
		datastore.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>())).ReturnsAsync((RefRecord?)null);
		Assert.IsNull(await ReadAsync());
		settings.ReadFromDataStore = false;
		Assert.AreEqual(s_scyllaBlob, (await ReadAsync())!.BlobIdentifier);

		Task<RefRecord?> ReadAsync() => cache.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, CancellationToken.None);
	}

	[TestMethod]
	[DataRow("ref", false)]
	[DataRow("ref", true)]
	[DataRow("blob", false)]
	[DataRow("blob", true)]
	[DataRow("regions", false)]
	[DataRow("regions", true)]
	[DataRow("cid", false)]
	[DataRow("cid", true)]
	public async Task SelectedReadWaitsForComparisonAsync(string kind, bool readFromDataStore)
	{
		await using GalileoTelemetryCapture telemetry = new();
		TaskCompletionSource comparison = new(TaskCreationOptions.RunContinuationsAsynchronously);
		Task read = ReadControlledAsync(kind, readFromDataStore,
			_ => readFromDataStore ? comparison.Task : Task.CompletedTask,
			_ => readFromDataStore ? Task.CompletedTask : comparison.Task,
			telemetry, CancellationToken.None);
		try
		{
			Assert.IsFalse(read.IsCompleted);
		}
		finally
		{
			comparison.TrySetResult();
		}
		await read;
	}

	[TestMethod]
	[DataRow("ref", false, false)]
	[DataRow("ref", false, true)]
	[DataRow("ref", true, false)]
	[DataRow("ref", true, true)]
	[DataRow("blob", false, false)]
	[DataRow("blob", false, true)]
	[DataRow("blob", true, false)]
	[DataRow("blob", true, true)]
	[DataRow("regions", false, false)]
	[DataRow("regions", false, true)]
	[DataRow("regions", true, false)]
	[DataRow("regions", true, true)]
	[DataRow("cid", false, false)]
	[DataRow("cid", false, true)]
	[DataRow("cid", true, false)]
	[DataRow("cid", true, true)]
	public async Task SelectedStoreOwnsFailuresAsync(string kind, bool readFromDataStore, bool failSelected)
	{
		await using GalileoTelemetryCapture telemetry = new();
		InvalidOperationException failure = new("Read failed");
		bool failScylla = readFromDataStore != failSelected;
		Task read = ReadControlledAsync(kind, readFromDataStore,
			_ => failScylla ? throw failure : Task.CompletedTask,
			_ => failScylla ? Task.CompletedTask : Task.FromException(failure),
			telemetry, CancellationToken.None);
		if (failSelected)
		{
			Assert.AreSame(failure, await Assert.ThrowsAsync<InvalidOperationException>(() => read));
		}
		else
		{
			await read;
		}
		Assert.AreEqual(0, telemetry.ScheduledCount);
	}

	[TestMethod]
	[DataRow("ref", false)]
	[DataRow("ref", true)]
	[DataRow("blob", false)]
	[DataRow("blob", true)]
	[DataRow("regions", false)]
	[DataRow("regions", true)]
	[DataRow("cid", false)]
	[DataRow("cid", true)]
	public async Task FailedSelectedReadCancelsAndObservesComparisonAsync(string kind, bool readFromDataStore)
	{
		await using GalileoTelemetryCapture telemetry = new();
		InvalidOperationException failure = new("Selected store unavailable");
		bool observed = false;
		Task read = ReadControlledAsync(kind, readFromDataStore,
			token => readFromDataStore ? ReadComparisonAsync(token) : Task.FromException(failure),
			token => readFromDataStore ? Task.FromException(failure) : ReadComparisonAsync(token),
			telemetry, CancellationToken.None);
		Exception actual = await Assert.ThrowsAsync<InvalidOperationException>(() => read.WaitAsync(TimeSpan.FromSeconds(10)));
		Assert.AreSame(failure, actual);
		Assert.IsTrue(observed);

		async Task ReadComparisonAsync(CancellationToken token)
		{
			try
			{
				await Task.Delay(Timeout.Infinite, token);
			}
			finally
			{
				observed = true;
			}
		}
	}

	[TestMethod]
	[DataRow("ref", true)]
	[DataRow("ref", false)]
	[DataRow("blob", true)]
	[DataRow("blob", false)]
	[DataRow("cid", true)]
	[DataRow("cid", false)]
	public async Task DataStoreFailuresPropagateAndScyllaFailuresSkipRepairAsync(string kind, bool failDataStore)
	{
		await using GalileoTelemetryCapture telemetry = new();
		InvalidOperationException failure = new("Backend unavailable");
		Func<Task> read;
		if (kind == "ref")
		{
			Mock<IReferencesStore> scylla = new(MockBehavior.Strict);
			Mock<IReferencesStore> datastore = new(MockBehavior.Strict);
			RefRecord result = Record(s_datastoreBlob, true);
			scylla.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>()))
				.Returns(() => failDataStore ? Task.FromResult<RefRecord?>(Record(s_scyllaBlob, true)) : Task.FromException<RefRecord?>(failure));
			datastore.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>()))
				.Returns(() => failDataStore ? Task.FromException<RefRecord?>(failure) : Task.FromResult<RefRecord?>(result));
			GalileoReferencesStore store = new(scylla.Object, datastore.Object, Options(), NullLogger<GalileoReferencesStore>.Instance, telemetry.Telemetry, telemetry.Run);
			read = async () => Assert.AreSame(result, await store.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None));
		}
		else if (kind == "blob")
		{
			Mock<IBlobIndex> scylla = new(MockBehavior.Strict);
			Mock<IBlobIndex> datastore = new(MockBehavior.Strict);
			scylla.Setup(s => s.BlobExistsInRegionAsync(s_namespace, s_scyllaBlob, null, It.IsAny<CancellationToken>()))
				.Returns(() => failDataStore ? Task.FromResult(false) : Task.FromException<bool>(failure));
			datastore.Setup(s => s.BlobExistsInRegionAsync(s_namespace, s_scyllaBlob, null, It.IsAny<CancellationToken>()))
				.Returns(() => failDataStore ? Task.FromException<bool>(failure) : Task.FromResult(true));
			GalileoBlobIndex store = new(scylla.Object, datastore.Object, Options(), NullLogger<GalileoBlobIndex>.Instance, telemetry.Telemetry, telemetry.Run);
			read = async () => Assert.IsTrue(await store.BlobExistsInRegionAsync(s_namespace, s_scyllaBlob));
		}
		else
		{
			Mock<IContentIdStore> scylla = new(MockBehavior.Strict);
			Mock<IContentIdStore> datastore = new(MockBehavior.Strict);
			ContentIdMapping result = new(100, [s_datastoreBlob]);
			scylla.Setup(s => s.GetContentIdMappingsAsync(s_namespace, s_cid, It.IsAny<CancellationToken>()))
				.Returns(() => failDataStore ? new[] { new ContentIdMapping(1, [s_scyllaBlob]) }.ToAsyncEnumerable() : throw failure);
			datastore.Setup(s => s.GetContentIdMappingsAsync(s_namespace, s_cid, It.IsAny<CancellationToken>()))
				.Returns(() => failDataStore ? throw failure : new[] { result }.ToAsyncEnumerable());
			GalileoContentIdStore store = new(scylla.Object, datastore.Object, Options(), NullLogger<GalileoContentIdStore>.Instance, telemetry.Telemetry, telemetry.Run);
			read = async () => CollectionAssert.AreEqual(new[] { result }, await store.GetContentIdMappingsAsync(s_namespace, s_cid).ToArrayAsync());
		}
		if (failDataStore)
		{
			Assert.AreSame(failure, await Assert.ThrowsAsync<InvalidOperationException>(read));
		}
		else
		{
			await read();
		}
		await telemetry.DrainAsync();
		telemetry.AssertCounts(kind, s_namespace.ToString(), 0, 0, 0, 0);
		Assert.AreEqual(0, telemetry.ScheduledCount);
	}

	[TestMethod]
	[DataRow("ref")]
	[DataRow("blob")]
	[DataRow("regions")]
	[DataRow("cid")]
	public async Task DataStoreResultHonorsRequestCancellationAsync(string kind)
	{
		await using GalileoTelemetryCapture telemetry = new();
		using CancellationTokenSource request = new();
		await request.CancelAsync();
		await Assert.ThrowsAsync<OperationCanceledException>(() => ReadControlledAsync(kind, true,
			_ => Task.CompletedTask, _ => Task.CompletedTask, telemetry, request.Token));
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task DataStoreContentIdMappingIsReturnedWithoutScyllaFallbackAsync(bool scyllaHasMapping)
	{
		await using GalileoTelemetryCapture telemetry = new();
		Mock<IContentIdStore> scylla = new(MockBehavior.Strict);
		Mock<IContentIdStore> datastore = new(MockBehavior.Strict);
		Mock<IBlobService> blobs = new(MockBehavior.Strict);
		blobs.Setup(s => s.ExistsInRootStoreAsync(s_namespace, s_datastoreBlob, CancellationToken.None)).ReturnsAsync(true);
		ContentIdMapping result = new(100, [s_datastoreBlob]);
		ContentIdMapping[] candidates = scyllaHasMapping ? [new(1, [s_datastoreBlob]), new(2, [s_scyllaBlob])] : [];
		scylla.Setup(s => s.GetContentIdMappingsAsync(s_namespace, s_cid, It.IsAny<CancellationToken>())).Returns(candidates.ToAsyncEnumerable());
		datastore.Setup(s => s.GetContentIdMappingsAsync(s_namespace, s_cid, It.IsAny<CancellationToken>())).Returns(new[] { result }.ToAsyncEnumerable());
		GalileoContentIdStore store = new(scylla.Object, datastore.Object, Options(), NullLogger<GalileoContentIdStore>.Instance, telemetry.Telemetry, telemetry.Run, blobService: new Lazy<IBlobService>(() => blobs.Object));
		CollectionAssert.AreEqual(new[] { result }, await store.GetContentIdMappingsAsync(s_namespace, s_cid).ToArrayAsync());
		await telemetry.DrainAsync();
		telemetry.AssertCounts("cid", s_namespace.ToString(), scyllaHasMapping ? 0 : 1, 0, 0, 0);
	}

	private static async Task ReadControlledAsync(string kind, bool readFromDataStore, Func<CancellationToken, Task> readScylla, Func<CancellationToken, Task> readDataStore, GalileoTelemetryCapture telemetry, CancellationToken cancellationToken)
	{
		IOptionsMonitor<GalileoSettings> settings = Monitor(new GalileoSettings { ReadFromDataStore = readFromDataStore, Repair = false });
		if (kind == "ref")
		{
			Mock<IReferencesStore> scylla = new(MockBehavior.Strict);
			Mock<IReferencesStore> datastore = new(MockBehavior.Strict);
			RefRecord scyllaRecord = Record(s_scyllaBlob, true);
			RefRecord datastoreRecord = Record(s_datastoreBlob, true);
			scylla.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>()))
				.Returns((NamespaceId ns, BucketId bucket, RefId key, IReferencesStore.FieldFlags fields, IReferencesStore.OperationFlags flags, CancellationToken token) => ReadRefAsync(readScylla, scyllaRecord, token));
			datastore.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>()))
				.Returns((NamespaceId ns, BucketId bucket, RefId key, IReferencesStore.FieldFlags fields, IReferencesStore.OperationFlags flags, CancellationToken token) => ReadRefAsync(readDataStore, datastoreRecord, token));
			GalileoReferencesStore store = new(scylla.Object, datastore.Object, settings, NullLogger<GalileoReferencesStore>.Instance, telemetry.Telemetry, telemetry.Run);
			Assert.AreSame(readFromDataStore ? datastoreRecord : scyllaRecord,
				await store.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, cancellationToken));
		}
		else if (kind == "blob")
		{
			Mock<IBlobIndex> scylla = new(MockBehavior.Strict);
			Mock<IBlobIndex> datastore = new(MockBehavior.Strict);
			scylla.Setup(s => s.BlobExistsInRegionAsync(s_namespace, s_scyllaBlob, null, It.IsAny<CancellationToken>()))
				.Returns((NamespaceId ns, BlobId blob, string? region, CancellationToken token) => ReadExistsAsync(readScylla, false, token));
			datastore.Setup(s => s.BlobExistsInRegionAsync(s_namespace, s_scyllaBlob, null, It.IsAny<CancellationToken>()))
				.Returns((NamespaceId ns, BlobId blob, string? region, CancellationToken token) => ReadExistsAsync(readDataStore, true, token));
			GalileoBlobIndex store = new(scylla.Object, datastore.Object, settings, NullLogger<GalileoBlobIndex>.Instance, telemetry.Telemetry, telemetry.Run);
			Assert.AreEqual(readFromDataStore, await store.BlobExistsInRegionAsync(s_namespace, s_scyllaBlob, cancellationToken: cancellationToken));
		}
		else if (kind == "regions")
		{
			Mock<IBlobIndex> scylla = new(MockBehavior.Strict);
			Mock<IBlobIndex> datastore = new(MockBehavior.Strict);
			scylla.Setup(s => s.GetBlobRegionsAsync(s_namespace, s_scyllaBlob, It.IsAny<CancellationToken>()))
				.Returns((NamespaceId ns, BlobId blob, CancellationToken token) => ReadRegionsAsync(readScylla, ["local", "remote"], token));
			datastore.Setup(s => s.GetBlobRegionsAsync(s_namespace, s_scyllaBlob, It.IsAny<CancellationToken>()))
				.Returns((NamespaceId ns, BlobId blob, CancellationToken token) => ReadRegionsAsync(readDataStore, ["local"], token));
			GalileoBlobIndex store = new(scylla.Object, datastore.Object, settings, NullLogger<GalileoBlobIndex>.Instance, telemetry.Telemetry, telemetry.Run);
			CollectionAssert.AreEqual(readFromDataStore ? new[] { "local" } : new[] { "local", "remote" },
				await store.GetBlobRegionsAsync(s_namespace, s_scyllaBlob, cancellationToken));
		}
		else
		{
			Assert.AreEqual("cid", kind);
			Mock<IContentIdStore> scylla = new(MockBehavior.Strict);
			Mock<IContentIdStore> datastore = new(MockBehavior.Strict);
			ContentIdMapping scyllaMapping = new(1, [s_scyllaBlob]);
			ContentIdMapping datastoreMapping = new(10, [s_datastoreBlob]);
			scylla.Setup(s => s.GetContentIdMappingsAsync(s_namespace, s_cid, It.IsAny<CancellationToken>()))
				.Returns((NamespaceId ns, ContentId cid, CancellationToken token) => ReadMappingsAsync(readScylla, scyllaMapping, token));
			datastore.Setup(s => s.GetContentIdMappingsAsync(s_namespace, s_cid, It.IsAny<CancellationToken>()))
				.Returns((NamespaceId ns, ContentId cid, CancellationToken token) => ReadMappingsAsync(readDataStore, datastoreMapping, token));
			GalileoContentIdStore store = new(scylla.Object, datastore.Object, settings, NullLogger<GalileoContentIdStore>.Instance, telemetry.Telemetry, telemetry.Run);
			ContentIdMapping[] mappings = await store.GetContentIdMappingsAsync(s_namespace, s_cid, cancellationToken).ToArrayAsync(cancellationToken);
			Assert.AreSame(readFromDataStore ? datastoreMapping : scyllaMapping, mappings[0]);
			if (readFromDataStore)
			{
				CollectionAssert.AreEqual(new[] { datastoreMapping }, mappings);
			}
		}

		static async Task<RefRecord?> ReadRefAsync(Func<CancellationToken, Task> read, RefRecord result, CancellationToken token)
		{
			await read(token);
			return result;
		}

		static async Task<bool> ReadExistsAsync(Func<CancellationToken, Task> read, bool result, CancellationToken token)
		{
			await read(token);
			return result;
		}

		static async Task<List<string>> ReadRegionsAsync(Func<CancellationToken, Task> read, List<string> result, CancellationToken token)
		{
			await read(token);
			return result;
		}

		static async IAsyncEnumerable<ContentIdMapping> ReadMappingsAsync(Func<CancellationToken, Task> read, ContentIdMapping result, [EnumeratorCancellation] CancellationToken token)
		{
			await read(token);
			yield return result;
		}
	}

	private static RefRecord Record(BlobId blob, bool finalized) => new(s_namespace, s_bucket, s_ref, DateTime.UtcNow, [3, 4], blob, finalized);

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task MetadataOnlyRefRepairLoadsInlinePayloadAsync(bool readFromDataStore)
	{
		await using GalileoTelemetryCapture telemetry = new();
		Mock<IReferencesStore> scylla = new(MockBehavior.Strict);
		Mock<IReferencesStore> datastore = new(MockBehavior.Strict);
		RefRecord metadata = new(s_namespace, s_bucket, s_ref, DateTime.UtcNow, null, s_scyllaBlob, true);
		scylla.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.None, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>())).ReturnsAsync(metadata);
		scylla.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.IncludePayload, IReferencesStore.OperationFlags.BypassCache, CancellationToken.None)).ReturnsAsync(Record(s_scyllaBlob, true));
		datastore.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.None, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>())).ReturnsAsync((RefRecord?)null);
		datastore.Setup(s => s.PutAsync(s_namespace, s_bucket, s_ref, s_scyllaBlob, It.Is<byte[]>(bytes => bytes.SequenceEqual(new byte[] { 3, 4 })), true, true, CancellationToken.None)).Returns(Task.CompletedTask);
		GalileoReferencesStore store = new(scylla.Object, datastore.Object, Monitor(new GalileoSettings { ReadFromDataStore = readFromDataStore }), NullLogger<GalileoReferencesStore>.Instance, telemetry.Telemetry, telemetry.Run);

		Assert.AreSame(readFromDataStore ? null : metadata, await store.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.None, IReferencesStore.OperationFlags.None));
		await telemetry.DrainAsync();
		scylla.VerifyAll();
		datastore.VerifyAll();
		telemetry.AssertCounts("ref", s_namespace.ToString(), 1, 1, 1, 0);
	}

	[TestMethod]
	[DataRow("ref")]
	[DataRow("bucket")]
	[DataRow("namespace")]
	public async Task RefDeletesReachBothStoresAsync(string kind)
	{
		await using GalileoTelemetryCapture telemetry = new();
		INamespacePolicyResolver policies = Mock.Of<INamespacePolicyResolver>(p => p.GetPoliciesForNs(s_namespace) == new NamespacePolicy());
		MemoryReferencesStore scylla = new(policies);
		MemoryReferencesStore datastore = new(policies);
		GalileoReferencesStore store = new(scylla, datastore, Options(repair: false), NullLogger<GalileoReferencesStore>.Instance, telemetry.Telemetry, telemetry.Run);
		await store.PutAsync(s_namespace, s_bucket, s_ref, s_scyllaBlob, [3, 4], isFinalized: true);
		Assert.IsNotNull(await store.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None));

		await DeleteAsync(store, kind);

		Assert.IsNull(await store.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None));
		Assert.IsNull(await scylla.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, CancellationToken.None));
	}

	[TestMethod]
	[DataRow("ref")]
	[DataRow("bucket")]
	[DataRow("namespace")]
	public async Task RefDeletesWaitForQueuedRepairsAsync(string kind)
	{
		await using GalileoTelemetryCapture telemetry = new();
		Mock<IReferencesStore> scylla = new(MockBehavior.Strict);
		Mock<IReferencesStore> datastore = new(MockBehavior.Strict);
		TaskCompletionSource releaseRepair = new(TaskCreationOptions.RunContinuationsAsynchronously);
		scylla.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>())).ReturnsAsync(Record(s_scyllaBlob, true));
		datastore.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>())).ReturnsAsync((RefRecord?)null);
		datastore.Setup(s => s.PutAsync(s_namespace, s_bucket, s_ref, s_scyllaBlob, It.IsAny<byte[]>(), true, true, CancellationToken.None)).Returns(Task.CompletedTask);
		SetupDeletes(scylla);
		SetupDeletes(datastore);
		GalileoReferencesStore store = new(scylla.Object, datastore.Object, Options(), NullLogger<GalileoReferencesStore>.Instance, telemetry.Telemetry,
			(operation, callback) => telemetry.Run(operation, async () =>
			{
				await releaseRepair.Task;
				await callback();
			}));
		Assert.IsNull(await store.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None));
		Task deletion = DeleteAsync(store, kind);
		try
		{
			Assert.IsFalse(deletion.IsCompleted);
			scylla.Verify(s => s.DeleteAsync(It.IsAny<NamespaceId>(), It.IsAny<BucketId>(), It.IsAny<RefId>(), It.IsAny<CancellationToken>()), Times.Never);
		}
		finally
		{
			releaseRepair.TrySetResult();
		}
		await deletion.WaitAsync(TimeSpan.FromSeconds(10));
		await telemetry.DrainAsync();
		datastore.Verify(s => s.PutAsync(s_namespace, s_bucket, s_ref, s_scyllaBlob, It.IsAny<byte[]>(), true, true, CancellationToken.None), Times.Once);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task RefRepairFailureDoesNotPreventDeletionAsync(bool schedulingFails)
	{
		await using GalileoTelemetryCapture telemetry = new();
		Mock<IReferencesStore> scylla = new(MockBehavior.Strict);
		Mock<IReferencesStore> datastore = new(MockBehavior.Strict);
		scylla.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>())).ReturnsAsync(Record(s_scyllaBlob, true));
		datastore.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>())).ReturnsAsync((RefRecord?)null);
		datastore.Setup(s => s.PutAsync(s_namespace, s_bucket, s_ref, s_scyllaBlob, It.IsAny<byte[]>(), true, true, CancellationToken.None)).ThrowsAsync(new InvalidOperationException("Repair failed"));
		SetupDeletes(scylla);
		SetupDeletes(datastore);
		GalileoReferencesStore store = new(scylla.Object, datastore.Object, Options(), NullLogger<GalileoReferencesStore>.Instance, telemetry.Telemetry,
			(operation, callback) => schedulingFails ? throw new InvalidOperationException("Scheduling failed") : telemetry.Run(operation, callback));

		Assert.IsNull(await store.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None));
		await telemetry.DrainAsync();
		Assert.IsTrue(await store.DeleteAsync(s_namespace, s_bucket, s_ref).WaitAsync(TimeSpan.FromSeconds(10)));
		datastore.Verify(s => s.DeleteAsync(s_namespace, s_bucket, s_ref, CancellationToken.None), Times.Once);
		telemetry.AssertCounts("ref", s_namespace.ToString(), 1, schedulingFails ? 0 : 1, 0, schedulingFails ? 0 : 1);
	}

	[TestMethod]
	[DataRow("ref")]
	[DataRow("bucket")]
	[DataRow("namespace")]
	public async Task RefReadSpanningDeleteDoesNotQueueStaleRepairAsync(string kind)
	{
		await using GalileoTelemetryCapture telemetry = new();
		Mock<IReferencesStore> scylla = new(MockBehavior.Strict);
		Mock<IReferencesStore> datastore = new(MockBehavior.Strict);
		TaskCompletionSource<RefRecord?> source = new(TaskCreationOptions.RunContinuationsAsynchronously);
		scylla.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>())).Returns(source.Task);
		datastore.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>())).ReturnsAsync((RefRecord?)null);
		SetupDeletes(scylla);
		SetupDeletes(datastore);
		GalileoReferencesStore store = new(scylla.Object, datastore.Object, Options(), NullLogger<GalileoReferencesStore>.Instance, telemetry.Telemetry, telemetry.Run);
		Task<RefRecord?> read = store.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None);
		try
		{
			await DeleteAsync(store, kind);
		}
		finally
		{
			source.TrySetResult(Record(s_scyllaBlob, true));
		}
		Assert.IsNull(await read);
		Assert.AreEqual(0, telemetry.ScheduledCount);
	}

	[TestMethod]
	public async Task RefDeletePropagatesDataStoreFailureAndCanBeRetriedAsync()
	{
		await using GalileoTelemetryCapture telemetry = new();
		Mock<IReferencesStore> scylla = new(MockBehavior.Strict);
		Mock<IReferencesStore> datastore = new(MockBehavior.Strict);
		SetupDeletes(scylla);
		InvalidOperationException failure = new("DataStore delete failed");
		datastore.SetupSequence(s => s.DeleteAsync(s_namespace, s_bucket, s_ref, CancellationToken.None)).ThrowsAsync(failure).ReturnsAsync(true);
		GalileoReferencesStore store = new(scylla.Object, datastore.Object, Options(), NullLogger<GalileoReferencesStore>.Instance, telemetry.Telemetry, telemetry.Run);
		Assert.AreSame(failure, await Assert.ThrowsAsync<InvalidOperationException>(() => store.DeleteAsync(s_namespace, s_bucket, s_ref)));
		Assert.IsTrue(await store.DeleteAsync(s_namespace, s_bucket, s_ref));
	}

	[TestMethod]
	public async Task RefCacheDoesNotRetainDataStoreResultAcrossSelectionRaceAsync()
	{
		await using GalileoTelemetryCapture telemetry = new();
		Mock<IOptionsMonitor<GalileoSettings>> settings = new();
		settings.SetupSequence(s => s.CurrentValue)
			.Returns(new GalileoSettings { Repair = false })
			.Returns(new GalileoSettings { ReadFromDataStore = true, Repair = false });
		Mock<IReferencesStore> scylla = new(MockBehavior.Strict);
		Mock<IReferencesStore> datastore = new(MockBehavior.Strict);
		scylla.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>())).ReturnsAsync(Record(s_scyllaBlob, true));
		datastore.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>())).ReturnsAsync(Record(s_datastoreBlob, true));
		GalileoReferencesStore store = new(scylla.Object, datastore.Object, settings.Object, NullLogger<GalileoReferencesStore>.Instance, telemetry.Telemetry, telemetry.Run);
		MemoryCachedReferencesStore cache = new(store, Monitor(new MemoryCacheReferencesSettings()), TracerProvider.Default.GetTracer("test"));
		await cache.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, CancellationToken.None);
		settings.Setup(s => s.CurrentValue).Returns(new GalileoSettings { Repair = false });
		RefRecord? result = await cache.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, CancellationToken.None);
		Assert.AreEqual(s_scyllaBlob, result!.BlobIdentifier);
	}

	[TestMethod]
	[DataRow(true, true)]
	[DataRow(false, true)]
	[DataRow(false, false)]
	public async Task ContentIdSharedRepresentationIsValidatedAsync(bool retainedAvailable, bool repair)
	{
		await using GalileoTelemetryCapture telemetry = new();
		Mock<IContentIdStore> scylla = new(MockBehavior.Strict);
		Mock<IContentIdStore> datastore = new(MockBehavior.Strict);
		Mock<IBlobService> blobs = new(MockBehavior.Strict);
		ContentIdMapping retained = new(1, [s_datastoreBlob]);
		ContentIdMapping replacement = new(10, [s_scyllaBlob]);
		scylla.Setup(s => s.GetContentIdMappingsAsync(s_namespace, s_cid, It.IsAny<CancellationToken>())).Returns(new[] { retained, replacement }.ToAsyncEnumerable());
		datastore.Setup(s => s.GetContentIdMappingsAsync(s_namespace, s_cid, It.IsAny<CancellationToken>())).Returns(new[] { retained }.ToAsyncEnumerable());
		blobs.Setup(s => s.ExistsInRootStoreAsync(s_namespace, s_datastoreBlob, CancellationToken.None)).ReturnsAsync(retainedAvailable);
		blobs.Setup(s => s.ExistsInRootStoreAsync(s_namespace, s_scyllaBlob, CancellationToken.None)).ReturnsAsync(true);
		datastore.Setup(s => s.PutAsync(s_namespace, s_cid, It.Is<BlobId[]>(ids => ids.SequenceEqual(new[] { s_scyllaBlob })), 10, 0, CancellationToken.None)).Returns(Task.CompletedTask);
		GalileoContentIdStore store = new(scylla.Object, datastore.Object, Options(repair: repair), NullLogger<GalileoContentIdStore>.Instance, telemetry.Telemetry, telemetry.Run, blobService: new Lazy<IBlobService>(() => blobs.Object));

		CollectionAssert.AreEqual(new[] { retained }, await store.GetContentIdMappingsAsync(s_namespace, s_cid).ToArrayAsync());
		await telemetry.DrainAsync();
		int repairs = !retainedAvailable && repair ? 1 : 0;
		telemetry.AssertCounts("cid", s_namespace.ToString(), retainedAvailable ? 0 : 1, repairs, repairs, 0);
		datastore.Verify(s => s.PutAsync(s_namespace, s_cid, It.IsAny<BlobId[]>(), 10, 0, CancellationToken.None), Times.Exactly(repairs));
	}

	[TestMethod]
	public async Task ContentIdRepairSkipsChunkedCandidatesAndDoesNotDependOnDataStoreIndexAsync()
	{
		await using GalileoTelemetryCapture telemetry = new();
		Mock<IContentIdStore> scylla = new(MockBehavior.Strict);
		Mock<IContentIdStore> datastore = new(MockBehavior.Strict);
		Mock<IBlobService> blobs = new(MockBehavior.Strict);
		ContentIdMapping[] candidates = [new(1, [s_datastoreBlob, s_scyllaBlob]), new(10, [s_scyllaBlob])];
		scylla.Setup(s => s.GetContentIdMappingsAsync(s_namespace, s_cid, It.IsAny<CancellationToken>())).Returns(candidates.ToAsyncEnumerable());
		datastore.Setup(s => s.GetContentIdMappingsAsync(s_namespace, s_cid, It.IsAny<CancellationToken>())).Returns(Array.Empty<ContentIdMapping>().ToAsyncEnumerable());
		blobs.Setup(s => s.ExistsAsync(s_namespace, It.IsAny<BlobId>(), null, false, CancellationToken.None)).ReturnsAsync(false);
		blobs.Setup(s => s.ExistsInRootStoreAsync(s_namespace, s_scyllaBlob, CancellationToken.None)).ReturnsAsync(true);
		datastore.Setup(s => s.PutAsync(s_namespace, s_cid, It.Is<BlobId[]>(ids => ids.SequenceEqual(new[] { s_scyllaBlob })), 10, 0, CancellationToken.None)).Returns(Task.CompletedTask);
		GalileoContentIdStore store = new(scylla.Object, datastore.Object, Options(), NullLogger<GalileoContentIdStore>.Instance, telemetry.Telemetry, telemetry.Run, blobService: new Lazy<IBlobService>(() => blobs.Object));
		Assert.AreEqual(0, (await store.GetContentIdMappingsAsync(s_namespace, s_cid).ToArrayAsync()).Length);
		await telemetry.DrainAsync();
		datastore.VerifyAll();
		blobs.Verify(s => s.ExistsInRootStoreAsync(s_namespace, s_scyllaBlob, CancellationToken.None), Times.Once);
		blobs.VerifyNoOtherCalls();
		telemetry.AssertCounts("cid", s_namespace.ToString(), 1, 1, 1, 0);
	}

	[TestMethod]
	[DataRow("replaced", false)]
	[DataRow("replaced", true)]
	[DataRow("deleted", false)]
	[DataRow("deleted", true)]
	[DataRow("unfinalized", false)]
	[DataRow("unfinalized", true)]
	public async Task RefComparisonDoesNotRepairFromStaleScyllaCacheAsync(string change, bool readFromDataStore)
	{
		await using GalileoTelemetryCapture telemetry = new();
		INamespacePolicyResolver policies = Mock.Of<INamespacePolicyResolver>(p => p.GetPoliciesForNs(s_namespace) == new NamespacePolicy());
		MemoryReferencesStore scylla = new(policies);
		MemoryReferencesStore datastore = new(policies);
		MemoryCachedReferencesStore cache = new(scylla, Monitor(new MemoryCacheReferencesSettings()), TracerProvider.Default.GetTracer("test"));
		await cache.PutAsync(s_namespace, s_bucket, s_ref, s_scyllaBlob, [3, 4], isFinalized: true);
		Assert.IsTrue((await cache.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, CancellationToken.None))!.IsFinalized);

		// A different instance changes both stores without invalidating this instance's cache.
		BlobId currentBlob = change == "replaced" ? s_datastoreBlob : s_scyllaBlob;
		if (change == "deleted")
		{
			await scylla.DeleteAsync(s_namespace, s_bucket, s_ref, CancellationToken.None);
		}
		else
		{
			await scylla.PutAsync(s_namespace, s_bucket, s_ref, currentBlob, [5, 6], change != "unfinalized", allowOverwrite: true);
			await datastore.PutAsync(s_namespace, s_bucket, s_ref, currentBlob, [5, 6], change != "unfinalized");
		}
		Assert.AreEqual(s_scyllaBlob, (await cache.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, CancellationToken.None))!.BlobIdentifier);
		GalileoReferencesStore store = new(cache, datastore, Monitor(new GalileoSettings { ReadFromDataStore = readFromDataStore }), NullLogger<GalileoReferencesStore>.Instance, telemetry.Telemetry, telemetry.Run);

		RefRecord? result = await store.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None);
		await telemetry.DrainAsync();
		RefRecord? retained = await datastore.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, CancellationToken.None);
		if (change == "deleted")
		{
			Assert.IsNull(result);
			Assert.IsNull(retained);
		}
		else
		{
			Assert.AreEqual(currentBlob, result!.BlobIdentifier);
			Assert.AreEqual(change != "unfinalized", result.IsFinalized);
			Assert.AreEqual(currentBlob, retained!.BlobIdentifier);
			Assert.AreEqual(change != "unfinalized", retained.IsFinalized);
			CollectionAssert.AreEqual(new byte[] { 5, 6 }, retained.InlinePayload);
		}
		Assert.AreEqual(0, telemetry.ScheduledCount);
	}

	[TestMethod]
	[DataRow("ref", false, false)]
	[DataRow("ref", true, false)]
	[DataRow("bucket", false, false)]
	[DataRow("bucket", true, false)]
	[DataRow("namespace", false, false)]
	[DataRow("namespace", true, false)]
	[DataRow("ref", false, true)]
	[DataRow("bucket", false, true)]
	[DataRow("namespace", false, true)]
	public async Task RefDeletesSuppressOnlyOverlappingRepairsAsync(string kind, bool finishDeleteBeforeRead, bool matching)
	{
		await using GalileoTelemetryCapture telemetry = new();
		Mock<IReferencesStore> scylla = new(MockBehavior.Strict);
		Mock<IReferencesStore> datastore = new(MockBehavior.Strict);
		NamespaceId ns = !matching && kind == "namespace" ? new("other") : s_namespace;
		BucketId bucket = !matching && kind == "bucket" ? new("other") : s_bucket;
		RefId key = !matching && kind == "ref" ? RefId.FromName("other") : s_ref;
		TaskCompletionSource<RefRecord?> source = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource releaseDelete = new(TaskCreationOptions.RunContinuationsAsynchronously);
		scylla.Setup(s => s.TryGetAsync(ns, bucket, key, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>())).Returns(source.Task);
		datastore.Setup(s => s.TryGetAsync(ns, bucket, key, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>())).ReturnsAsync((RefRecord?)null);
		datastore.Setup(s => s.PutAsync(ns, bucket, key, s_scyllaBlob, It.IsAny<byte[]>(), true, true, CancellationToken.None)).Returns(Task.CompletedTask);
		SetupDeletes(datastore);
		scylla.Setup(s => s.DeleteAsync(s_namespace, s_bucket, s_ref, CancellationToken.None)).Returns(async () =>
		{
			await releaseDelete.Task;
			return true;
		});
		scylla.Setup(s => s.DeleteBucketAsync(s_namespace, s_bucket, CancellationToken.None)).Returns(async () =>
		{
			await releaseDelete.Task;
			return 1L;
		});
		scylla.Setup(s => s.DropNamespaceAsync(s_namespace, CancellationToken.None)).Returns(async () =>
		{
			await releaseDelete.Task;
			return 1L;
		});
		GalileoReferencesStore store = new(scylla.Object, datastore.Object, Options(), NullLogger<GalileoReferencesStore>.Instance, telemetry.Telemetry, telemetry.Run);
		// Matching reads begin during deletion; unrelated reads span either an active or a completed delete.
		Task<RefRecord?>? read = matching ? null : store.TryGetAsync(ns, bucket, key, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None);
		Task deletion = DeleteAsync(store, kind);
		try
		{
			Assert.IsFalse(deletion.IsCompleted);
			read ??= store.TryGetAsync(ns, bucket, key, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None);
			if (finishDeleteBeforeRead)
			{
				releaseDelete.SetResult();
				await deletion;
			}
			source.SetResult(new RefRecord(ns, bucket, key, DateTime.UtcNow, [3, 4], s_scyllaBlob, true));
			Assert.IsNull(await read);
			await telemetry.DrainAsync();
			Assert.AreEqual(matching ? 0 : 1, telemetry.ScheduledCount);
			datastore.Verify(s => s.PutAsync(ns, bucket, key, s_scyllaBlob, It.IsAny<byte[]>(), true, true, CancellationToken.None), Times.Exactly(matching ? 0 : 1));
		}
		finally
		{
			source.TrySetResult(null);
			releaseDelete.TrySetResult();
			await deletion;
		}
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task FailedOrCancelledDeleteDoesNotBlockLaterRepairAsync(bool cancelled)
	{
		await using GalileoTelemetryCapture telemetry = new();
		using CancellationTokenSource cancellation = new();
		Mock<IReferencesStore> scylla = new(MockBehavior.Strict);
		Mock<IReferencesStore> datastore = new(MockBehavior.Strict);
		TaskCompletionSource<bool> deletion = new(TaskCreationOptions.RunContinuationsAsynchronously);
		scylla.Setup(s => s.DeleteAsync(s_namespace, s_bucket, s_ref, cancellation.Token)).Returns(() => deletion.Task.WaitAsync(cancellation.Token));
		scylla.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>())).ReturnsAsync(Record(s_scyllaBlob, true));
		datastore.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>())).ReturnsAsync((RefRecord?)null);
		datastore.Setup(s => s.PutAsync(s_namespace, s_bucket, s_ref, s_scyllaBlob, It.IsAny<byte[]>(), true, true, CancellationToken.None)).Returns(Task.CompletedTask);
		GalileoReferencesStore store = new(scylla.Object, datastore.Object, Options(), NullLogger<GalileoReferencesStore>.Instance, telemetry.Telemetry, telemetry.Run);
		Task<bool> pendingDelete = store.DeleteAsync(s_namespace, s_bucket, s_ref, cancellation.Token);
		if (cancelled)
		{
			await cancellation.CancelAsync();
			await Assert.ThrowsAsync<OperationCanceledException>(() => pendingDelete);
			deletion.SetResult(true);
		}
		else
		{
			deletion.SetException(new RemoteServiceException("Scylla unavailable"));
			await Assert.ThrowsAsync<RemoteServiceException>(() => pendingDelete);
		}

		Assert.IsNull(await store.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None));
		await telemetry.DrainAsync();

		datastore.Verify(s => s.PutAsync(s_namespace, s_bucket, s_ref, s_scyllaBlob, It.IsAny<byte[]>(), true, true, CancellationToken.None), Times.Once);
		Assert.AreEqual(1, telemetry.ScheduledCount);
	}

	private static void SetupDeletes(Mock<IReferencesStore> store)
	{
		store.Setup(s => s.DeleteAsync(s_namespace, s_bucket, s_ref, CancellationToken.None)).ReturnsAsync(true);
		store.Setup(s => s.DeleteBucketAsync(s_namespace, s_bucket, CancellationToken.None)).ReturnsAsync(1);
		store.Setup(s => s.DropNamespaceAsync(s_namespace, CancellationToken.None)).ReturnsAsync(1);
	}

	private static async Task DeleteAsync(GalileoReferencesStore store, string kind)
	{
		switch (kind)
		{
			case "ref":
				Assert.IsTrue(await store.DeleteAsync(s_namespace, s_bucket, s_ref));
				break;
			case "bucket":
				Assert.AreEqual(1L, await store.DeleteBucketAsync(s_namespace, s_bucket));
				break;
			case "namespace":
				Assert.AreEqual(1L, await store.DropNamespaceAsync(s_namespace));
				break;
			default:
				throw new ArgumentOutOfRangeException(nameof(kind));
		}
	}

	private static IOptionsMonitor<GalileoSettings> Options(bool repair = true, bool writeOnly = false) => Monitor(new GalileoSettings { ReadFromDataStore = true, Repair = repair, WriteOnly = writeOnly });
	private static IOptionsMonitor<T> Monitor<T>(T settings) where T : class => Mock.Of<IOptionsMonitor<T>>(s => s.CurrentValue == settings);
}
