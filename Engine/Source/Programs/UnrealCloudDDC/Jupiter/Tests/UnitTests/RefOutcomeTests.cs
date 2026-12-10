// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Net.Http.Json;
using System.Runtime.ExceptionServices;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Serialization;
using Jupiter.Common;
using Jupiter.Controllers;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Jupiter.Implementation.Objects;
using Microsoft.AspNetCore.Http;
using Microsoft.AspNetCore.Mvc;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using Moq.Protected;
using OpenTelemetry.Trace;

namespace Jupiter.Tests.Unit;

[TestClass]
[DoNotParallelize]
public class RefOutcomeTests
{
	private static readonly NamespaceId s_ns = new NamespaceId("ref-outcomes");
	private static readonly BucketId s_bucket = new BucketId("bucket");
	private static readonly RefId s_key = RefId.FromName("key");
	private static readonly BlobId s_blob = new BlobId(new byte[20]);
	private static readonly Tracer s_tracer = TracerProvider.Default.GetTracer("ref-outcomes");

	[TestMethod]
	public async Task MissingRefsDoNotThrowThroughCacheAndServiceAsync()
	{
		using Meter meter = new Meter("ref-outcomes-test");
		IReferencesStore memory = new MemoryReferencesStore(Policies());
		MemoryCachedReferencesStore cache = new MemoryCachedReferencesStore(memory, Options(new MemoryCacheReferencesSettings()), s_tracer);
		ObjectService service = Service(cache, meter);
		// Warm all measured paths before installing a process-wide first-chance observer.
		await ExerciseAsync();
		using FirstChanceCounter counter = new FirstChanceCounter();
		for (int i = 0; i < 100; i++)
		{
			await ExerciseAsync();
		}
		Assert.AreEqual(0, counter.Count);

		async Task ExerciseAsync()
		{
			Assert.IsNull(await service.TryGetAsync(s_ns, s_bucket, s_key));
			Assert.IsFalse(await service.ExistsAsync(s_ns, s_bucket, s_key, throwOnIncompleteState: true));
			Assert.IsNull(await service.TryGetReferencedBlobsAsync(s_ns, s_bucket, s_key));
			Assert.IsFalse(await service.DeleteAsync(s_ns, s_bucket, s_key, CancellationToken.None));
			Assert.IsFalse(await memory.DeleteAsync(s_ns, s_bucket, s_key));
		}
	}

	[TestMethod]
	public async Task MissIsNotCachedAndReturnedPayloadRemainsOwnedByCallerAsync()
	{
		using Meter meter = new Meter("ref-outcomes-test");
		IReferencesStore memory = new MemoryReferencesStore(Policies());
		MemoryCachedReferencesStore cache = new MemoryCachedReferencesStore(memory, Options(new MemoryCacheReferencesSettings()), s_tracer);
		ObjectService service = Service(cache, meter);
		Assert.IsNull(await service.TryGetAsync(s_ns, s_bucket, s_key));
		await memory.PutAsync(s_ns, s_bucket, s_key, s_blob, [1, 2, 3], true);
		(RefRecord Record, BlobContents? Blob)? result = await service.TryGetAsync(s_ns, s_bucket, s_key, doLastAccessTracking: false);
		Assert.IsNotNull(result);
		await using BlobContents? contents = result.Value.Blob;
		Assert.IsNotNull(contents);
		byte[] firstByte = new byte[1];
		Assert.AreEqual(1, await contents.Stream.ReadAsync(firstByte));
		Assert.AreEqual((byte)1, firstByte[0]);
		Assert.AreEqual(s_blob, result.Value.Record.BlobIdentifier);
		Assert.IsTrue(await service.DeleteAsync(s_ns, s_bucket, s_key, CancellationToken.None));
		Assert.IsNull(await service.TryGetAsync(s_ns, s_bucket, s_key));
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task UnknownLivenessAndStorageFailureRemainExceptionalAsync(bool incomplete)
	{
		using Meter meter = new Meter("ref-outcomes-test");
		Mock<IReferencesStore> store = new Mock<IReferencesStore>(MockBehavior.Strict);
		Exception failure = incomplete
			? new PartitionStateIncompleteException(TableType.Ref, new KeyspaceId("test"), "prefix")
			: new RemoteServiceException("Scylla unavailable", new TimeoutException());
		store.Setup(s => s.TryGetAsync(s_ns, s_bucket, s_key, IReferencesStore.FieldFlags.None,
			IReferencesStore.OperationFlags.BypassCache | IReferencesStore.OperationFlags.ThrowOnIncompleteState, It.IsAny<CancellationToken>())).ThrowsAsync(failure);
		ObjectService service = Service(store.Object, meter);
		foreach (Func<Task> action in new Func<Task>[]
		{
			() => service.ExistsAsync(s_ns, s_bucket, s_key, throwOnIncompleteState: true),
			() => service.DeleteAsync(s_ns, s_bucket, s_key, CancellationToken.None)
		})
		{
			Exception observed = incomplete
				? await Assert.ThrowsExactlyAsync<PartitionStateIncompleteException>(action)
				: await Assert.ThrowsExactlyAsync<RemoteServiceException>(action);
			Assert.AreSame(failure, observed);
		}
		store.Verify(s => s.DeleteAsync(It.IsAny<NamespaceId>(), It.IsAny<BucketId>(), It.IsAny<RefId>(), It.IsAny<CancellationToken>()), Times.Never);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task StaleTrackingCleanupUsesStoreDeleteAndIsIdempotentAsync(bool storeReportsDeletion)
	{
		using Meter meter = new Meter("ref-outcomes-test");
		Mock<IReferencesStore> store = new Mock<IReferencesStore>(MockBehavior.Strict);
		Mock<IBlobIndex> index = new Mock<IBlobIndex>();
		Mock<IReplicationLog> replication = new Mock<IReplicationLog>(MockBehavior.Strict);
		DateTime scannedTime = DateTime.UtcNow.AddDays(-30);
		bool tracked = true;
		store.Setup(s => s.CleanupTrackedStateAsync()).Returns(Task.CompletedTask);
		store.Setup(s => s.GetRecordsAsync(It.IsAny<CancellationToken>())).Returns(() =>
			(tracked ? new[] { (s_ns, s_bucket, s_key, scannedTime) } : Array.Empty<(NamespaceId, BucketId, RefId, DateTime)>()).ToAsyncEnumerable());
		store.Setup(s => s.TryGetAsync(s_ns, s_bucket, s_key, It.IsAny<IReferencesStore.FieldFlags>(), It.IsAny<IReferencesStore.OperationFlags>(), It.IsAny<CancellationToken>()))
			.ReturnsAsync((RefRecord?)null);
		store.Setup(s => s.DeleteAsync(s_ns, s_bucket, s_key, It.IsAny<CancellationToken>()))
			.Callback(() =>
			{
				// Model the normal store delete removing surviving tracking even though the lookup missed.
				tracked = false;
			})
			.ReturnsAsync(storeReportsDeletion);
		ObjectService service = Service(store.Object, meter, index.Object);
		RefLastAccessCleanup cleanup = Cleanup(store.Object, service, index.Object, replication.Object, meter, stats: true, replicate: true);
		using FirstChanceCounter counter = new FirstChanceCounter();
		Assert.AreEqual(1, await cleanup.Cleanup(CancellationToken.None));
		Assert.AreEqual(0, await cleanup.Cleanup(CancellationToken.None));
		Assert.AreEqual(0, counter.Count);
		Assert.IsFalse(tracked);
		store.Verify(s => s.DeleteAsync(s_ns, s_bucket, s_key, It.IsAny<CancellationToken>()), Times.Once);
		index.Verify(s => s.RemoveReferencesAsync(It.IsAny<NamespaceId>(), It.IsAny<BlobId>(), It.IsAny<List<BaseBlobReference>>(), It.IsAny<CancellationToken>()), Times.Never);
		replication.VerifyNoOtherCalls();
	}

	[TestMethod]
	[DataRow(false, false)]
	[DataRow(false, true)]
	[DataRow(true, false)]
	[DataRow(true, true)]
	public async Task CleanupPreservesTraversalFailureAndBestEffortValidationPolicyAsync(bool traversalFailure, bool unfinalized)
	{
		using Meter meter = new("ref-outcomes-test");
		Mock<IReferencesStore> store = new();
		DateTime lastAccess = DateTime.UtcNow.AddDays(unfinalized ? -1 : -30);
		store.Setup(s => s.GetRecordsAsync(It.IsAny<CancellationToken>())).Returns(new[] { (s_ns, s_bucket, s_key, lastAccess) }.ToAsyncEnumerable());
		store.Setup(s => s.TryGetAsync(s_ns, s_bucket, s_key, It.IsAny<IReferencesStore.FieldFlags>(), It.IsAny<IReferencesStore.OperationFlags>(), It.IsAny<CancellationToken>()))
			.ReturnsAsync(new RefRecord(s_ns, s_bucket, s_key, lastAccess, [1], s_blob, !unfinalized));
		ReferenceResolutionSummary summary = new(Array.Empty<ContentId>(), traversalFailure ? Array.Empty<BlobId>() : new[] { s_blob }, traversalFailure ? new[] { s_blob } : Array.Empty<BlobId>());
		Mock<IRefService> service = new();
		service.Setup(s => s.TryGetReferencedBlobsAsync(s_ns, s_bucket, s_key, It.IsAny<CancellationToken>())).ReturnsAsync(new ReferenceResolutionResult(Array.Empty<BlobId>(), summary));
		service.Setup(s => s.DeleteAsync(s_ns, s_bucket, s_key, It.IsAny<CancellationToken>())).ReturnsAsync(true);
		Mock<IBlobIndex> index = new();
		Mock<IReplicationLog> replication = new();
		RefLastAccessCleanup cleanup = Cleanup(store.Object, service.Object, index.Object, replication.Object, meter, stats: true, replicate: true);
		Assert.AreEqual(traversalFailure ? 0 : 1, await cleanup.Cleanup(CancellationToken.None));
		service.Verify(s => s.DeleteAsync(s_ns, s_bucket, s_key, It.IsAny<CancellationToken>()), traversalFailure ? Times.Never : Times.Once);
		replication.Verify(r => r.InsertDeleteEventAsync(s_ns, s_bucket, s_key, null), traversalFailure ? Times.Never : Times.Once);
	}

	[TestMethod]
	[DataRow(false, false)]
	[DataRow(true, false)]
	[DataRow(false, true)]
	[DataRow(true, true)]
	public async Task CleanupCountsCompletedOperationsAndHonorsReplicationPolicyAsync(bool replicate, bool unfinalized)
	{
		using Meter meter = new Meter("ref-outcomes-test");
		IReferencesStore store = new MemoryReferencesStore(Policies());
		await store.PutAsync(s_ns, s_bucket, s_key, s_blob, [1], !unfinalized);
		await store.UpdateLastAccessTimeAsync(s_ns, s_bucket, s_key, DateTime.UtcNow.AddDays(unfinalized ? -1 : -30));
		RefId recentFinalized = RefId.FromName("recent-finalized");
		RefId freshUnfinalized = RefId.FromName("fresh-unfinalized");
		await store.PutAsync(s_ns, s_bucket, recentFinalized, s_blob, [1], true);
		await store.UpdateLastAccessTimeAsync(s_ns, s_bucket, recentFinalized, DateTime.UtcNow.AddDays(-1));
		await store.PutAsync(s_ns, s_bucket, freshUnfinalized, s_blob, [1], false);
		Mock<IReplicationLog> replication = new Mock<IReplicationLog>();
		Mock<IBlobIndex> index = new Mock<IBlobIndex>();
		ObjectService service = Service(store, meter, index.Object);
		RefLastAccessCleanup cleanup = Cleanup(store, service, index.Object, replication.Object, meter, stats: false, replicate);
		Assert.AreEqual(1, await cleanup.Cleanup(CancellationToken.None));
		Assert.AreEqual(0, await cleanup.Cleanup(CancellationToken.None));
		replication.Verify(s => s.InsertDeleteEventAsync(s_ns, s_bucket, s_key, null), replicate ? Times.Once : Times.Never);
		Assert.IsNotNull(await store.TryGetAsync(s_ns, s_bucket, recentFinalized, IReferencesStore.FieldFlags.None, IReferencesStore.OperationFlags.None));
		Assert.IsNotNull(await store.TryGetAsync(s_ns, s_bucket, freshUnfinalized, IReferencesStore.FieldFlags.None, IReferencesStore.OperationFlags.None));
	}

	[TestMethod]
	[DataRow(false, false)]
	[DataRow(true, false)]
	[DataRow(false, true)]
	public async Task CleanupReportsCompletionOrFailureAsync(bool deleted, bool failure)
	{
		using Meter meter = new Meter("ref-outcomes-test");
		ConcurrentDictionary<string, long> outcomes = new();
		using MeterListener listener = new MeterListener();
		listener.InstrumentPublished = (instrument, owner) =>
		{
			if (instrument.Meter == meter && instrument.Name == "refs.cleanup")
			{
				owner.EnableMeasurementEvents(instrument);
			}
		};
		listener.SetMeasurementEventCallback<long>((_, value, tags, _) =>
		{
			foreach (KeyValuePair<string, object?> tag in tags)
			{
				if (tag.Key == "outcome")
				{
					outcomes.AddOrUpdate((string)tag.Value!, value, (_, previous) => previous + value);
				}
			}
		});
		listener.Start();
		Mock<IReferencesStore> store = new Mock<IReferencesStore>();
		store.Setup(s => s.GetRecordsAsync(It.IsAny<CancellationToken>())).Returns(new[] { (s_ns, s_bucket, s_key, DateTime.UtcNow.AddDays(-30)) }.ToAsyncEnumerable());
		Mock<IRefService> service = new Mock<IRefService>();
		Moq.Language.Flow.ISetup<IRefService, Task<bool>> delete = service.Setup(s => s.DeleteAsync(s_ns, s_bucket, s_key, It.IsAny<CancellationToken>()));
		if (failure)
		{
			delete.ThrowsAsync(new RemoteServiceException("unavailable", new TimeoutException()));
		}
		else
		{
			delete.ReturnsAsync(deleted);
		}
		RefLastAccessCleanup cleanup = Cleanup(store.Object, service.Object, Mock.Of<IBlobIndex>(), Mock.Of<IReplicationLog>(), meter, stats: false, replicate: true);
		Assert.AreEqual(failure ? 0 : 1, await cleanup.Cleanup(CancellationToken.None));
		Assert.AreEqual(1, outcomes.Count);
		Assert.AreEqual(1L, outcomes[failure ? "failure" : "completed"]);
	}

	[TestMethod]
	public async Task CleanupReportsConsideredDecisionsAndDurationAsync()
	{
		using Meter meter = new Meter("ref-outcomes-test");
		using CleanupMetrics metrics = new CleanupMetrics(meter);
		IReferencesStore store = new MemoryReferencesStore(Policies());
		RefId finalized = RefId.FromName("finalized");
		RefId unfinalized = RefId.FromName("unfinalized");
		RefId recent = RefId.FromName("recent");
		await store.PutAsync(s_ns, s_bucket, s_key, s_blob, [1], true);
		await store.UpdateLastAccessTimeAsync(s_ns, s_bucket, s_key, DateTime.UtcNow.AddDays(-30));
		await store.PutAsync(s_ns, s_bucket, finalized, s_blob, [1], true);
		await store.UpdateLastAccessTimeAsync(s_ns, s_bucket, finalized, DateTime.UtcNow.AddDays(-1));
		await store.PutAsync(s_ns, s_bucket, unfinalized, s_blob, [1], false);
		await store.UpdateLastAccessTimeAsync(s_ns, s_bucket, unfinalized, DateTime.UtcNow.AddDays(-1));
		await store.PutAsync(s_ns, s_bucket, recent, s_blob, [1], false);
		IBlobIndex index = Mock.Of<IBlobIndex>();
		ObjectService service = Service(store, meter, index);
		RefLastAccessCleanup cleanup = Cleanup(store, service, index, Mock.Of<IReplicationLog>(), meter, stats: false, replicate: false);

		Assert.AreEqual(7, metrics.Considered.Count);
		Assert.IsTrue(metrics.Considered.Values.All(count => count == 0));

		Assert.AreEqual(2, await cleanup.Cleanup(CancellationToken.None));

		Assert.AreEqual(1L, metrics.Considered["expired"]);
		Assert.AreEqual(1L, metrics.Considered["unfinalized"]);
		Assert.AreEqual(1L, metrics.Considered["finalized"]);
		Assert.AreEqual(1L, metrics.Considered["recent"]);
		Assert.AreEqual(0L, metrics.Considered["missing"]);
		Assert.AreEqual(0L, metrics.Considered["lookup_failed"]);
		Assert.AreEqual(0L, metrics.Considered["canceled"]);
		Assert.AreEqual(1, metrics.Durations.Count);
		Assert.AreEqual("completed", metrics.Durations.Single().Outcome);
		Assert.IsTrue(metrics.Durations.Single().Seconds >= 0);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task CleanupRecordsDurationOfFailedAndCanceledRunsAsync(bool canceled)
	{
		using Meter meter = new Meter("ref-outcomes-test");
		using CleanupMetrics metrics = new CleanupMetrics(meter);
		Mock<IReferencesStore> store = new Mock<IReferencesStore>();
		store.Setup(s => s.GetRecordsAsync(It.IsAny<CancellationToken>())).Returns(() => AsyncEnumerable.Range(0, 1)
			.Select<int, (NamespaceId, BucketId, RefId, DateTime)>(_ => throw new RemoteServiceException("Scylla unavailable", new TimeoutException())));
		RefLastAccessCleanup cleanup = Cleanup(store.Object, Mock.Of<IRefService>(), Mock.Of<IBlobIndex>(), Mock.Of<IReplicationLog>(), meter, stats: false, replicate: false);
		using CancellationTokenSource cancellation = new CancellationTokenSource();
		if (canceled)
		{
			await cancellation.CancelAsync();
			await Assert.ThrowsAsync<OperationCanceledException>(() => cleanup.Cleanup(cancellation.Token));
		}
		else
		{
			await Assert.ThrowsExactlyAsync<RemoteServiceException>(() => cleanup.Cleanup(cancellation.Token));
		}

		Assert.AreEqual(1, metrics.Durations.Count);
		Assert.AreEqual(canceled ? "canceled" : "failed", metrics.Durations.Single().Outcome);
		Assert.IsTrue(metrics.Durations.Single().Seconds >= 0);
	}

	private sealed class CleanupMetrics : IDisposable
	{
		private readonly MeterListener _listener = new MeterListener();
		public ConcurrentDictionary<string, long> Considered { get; } = new();
		public ConcurrentQueue<(double Seconds, string? Outcome)> Durations { get; } = new();

		public CleanupMetrics(Meter meter)
		{
			_listener.InstrumentPublished = (instrument, owner) =>
			{
				if (instrument.Meter == meter && instrument.Name.StartsWith("refs.cleanup.", StringComparison.Ordinal))
				{
					owner.EnableMeasurementEvents(instrument);
				}
			};
			_listener.SetMeasurementEventCallback<long>((instrument, value, tags, _) =>
			{
				if (instrument.Name == "refs.cleanup.considered")
				{
					Considered.AddOrUpdate(OutcomeOf(tags)!, value, (_, previous) => previous + value);
				}
			});
			_listener.SetMeasurementEventCallback<double>((instrument, value, tags, _) =>
			{
				if (instrument.Name == "refs.cleanup.last_duration")
				{
					Durations.Enqueue((value, OutcomeOf(tags)));
				}
			});
			_listener.Start();
		}

		private static string? OutcomeOf(ReadOnlySpan<KeyValuePair<string, object?>> tags)
		{
			foreach (KeyValuePair<string, object?> tag in tags)
			{
				if (tag.Key == "outcome")
				{
					return (string?)tag.Value;
				}
			}
			return null;
		}

		public void Dispose() => _listener.Dispose();
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task UnfinalizedLookupFailureDoesNotStopOtherRefCleanupAsync(bool incomplete)
	{
		using Meter meter = new Meter("ref-outcomes-test");
		ConcurrentDictionary<string, long> outcomes = new();
		using MeterListener listener = new MeterListener();
		listener.InstrumentPublished = (instrument, owner) =>
		{
			if (instrument.Meter == meter && instrument.Name == "refs.cleanup")
			{
				owner.EnableMeasurementEvents(instrument);
			}
		};
		listener.SetMeasurementEventCallback<long>((_, value, tags, _) =>
		{
			foreach (KeyValuePair<string, object?> tag in tags)
			{
				if (tag.Key == "outcome")
				{
					outcomes.AddOrUpdate((string)tag.Value!, value, (_, previous) => previous + value);
				}
			}
		});
		listener.Start();
		RefId healthyRef = RefId.FromName("healthy");
		Mock<IReferencesStore> store = new Mock<IReferencesStore>();
		store.Setup(s => s.GetRecordsAsync(It.IsAny<CancellationToken>())).Returns(new[]
		{
			(s_ns, s_bucket, s_key, DateTime.Now.AddHours(-3)),
			(s_ns, s_bucket, healthyRef, DateTime.Now.AddDays(-30))
		}.ToAsyncEnumerable());
		Exception failure = incomplete
			? new PartitionStateIncompleteException(TableType.Ref, new KeyspaceId("test"), "prefix")
			: new RemoteServiceException("unavailable", new TimeoutException());
		store.Setup(s => s.TryGetAsync(s_ns, s_bucket, s_key, IReferencesStore.FieldFlags.None,
			IReferencesStore.OperationFlags.BypassCache | IReferencesStore.OperationFlags.ThrowOnIncompleteState, It.IsAny<CancellationToken>())).ThrowsAsync(failure);
		Mock<IRefService> service = new Mock<IRefService>(MockBehavior.Strict);
		service.Setup(s => s.DeleteAsync(s_ns, s_bucket, healthyRef, It.IsAny<CancellationToken>())).ReturnsAsync(true);
		RefLastAccessCleanup cleanup = new RefLastAccessCleanup(
			Options(new GCSettings { OrphanRefMaxParallelOperations = 1, WriteDeleteToReplicationLog = false }),
			Options(new UnrealCloudDDCSettings { EnableBucketStatsTracking = false }),
			store.Object, service.Object, Mock.Of<IBlobIndex>(), service.Object, Mock.Of<IReplicationLog>(), Policies(), meter, s_tracer, NullLogger<RefLastAccessCleanup>.Instance);

		Assert.AreEqual(1, await cleanup.Cleanup(CancellationToken.None));
		Assert.AreEqual(1L, outcomes["failure"]);
		Assert.AreEqual(1L, outcomes["completed"]);
		service.Verify(s => s.DeleteAsync(s_ns, s_bucket, s_key, It.IsAny<CancellationToken>()), Times.Never);
		service.Verify(s => s.DeleteAsync(s_ns, s_bucket, healthyRef, It.IsAny<CancellationToken>()), Times.Once);
	}

	[TestMethod]
	public async Task CancellationDuringUnfinalizedLookupStillCancelsCleanupAsync()
	{
		using Meter meter = new Meter("ref-outcomes-test");
		using CancellationTokenSource cancellation = new CancellationTokenSource();
		Mock<IReferencesStore> store = new Mock<IReferencesStore>();
		store.Setup(s => s.GetRecordsAsync(It.IsAny<CancellationToken>())).Returns(new[] { (s_ns, s_bucket, s_key, DateTime.Now.AddHours(-3)) }.ToAsyncEnumerable());
		store.Setup(s => s.TryGetAsync(s_ns, s_bucket, s_key, IReferencesStore.FieldFlags.None,
			IReferencesStore.OperationFlags.BypassCache | IReferencesStore.OperationFlags.ThrowOnIncompleteState, It.IsAny<CancellationToken>()))
			.Returns(async () =>
			{
				await cancellation.CancelAsync();
				cancellation.Token.ThrowIfCancellationRequested();
				return (RefRecord?)null;
			});
		Mock<IRefService> service = new Mock<IRefService>(MockBehavior.Strict);
		RefLastAccessCleanup cleanup = Cleanup(store.Object, service.Object, Mock.Of<IBlobIndex>(), Mock.Of<IReplicationLog>(), meter, stats: false, replicate: false);
		await Assert.ThrowsAsync<OperationCanceledException>(() => cleanup.Cleanup(cancellation.Token));
		service.VerifyNoOtherCalls();
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	public async Task ReferencesEndpointDisposesPayloadAfterResolutionAsync(int failure)
	{
		await using BlobContents contents = new BlobContents(CbObject.Empty.GetView().ToArray());
		RefRecord record = new RefRecord(s_ns, s_bucket, s_key, DateTime.UtcNow, null, s_blob, true);
		Mock<IRefService> service = new Mock<IRefService>(MockBehavior.Strict);
		service.Setup(s => s.TryGetAsync(s_ns, s_bucket, s_key, It.IsAny<string[]>(), false, false, It.IsAny<CancellationToken>()))
			.ReturnsAsync(((RefRecord Record, BlobContents? Blob)?)(record, contents));
		Mock<IReferenceResolver> resolver = new Mock<IReferenceResolver>(MockBehavior.Strict);
		async IAsyncEnumerable<ReferenceResolutionItem> ResolveAsync()
		{
			await Task.CompletedTask;
			if (failure == 1)
			{
				yield return ReferenceResolutionItem.Missing(ContentId.FromBlobIdentifier(s_blob));
			}
			else if (failure == 2)
			{
				yield return ReferenceResolutionItem.Missing(s_blob);
			}
		}
		resolver.Setup(r => r.ResolveReferencesAsync(s_ns, It.IsAny<CbObject>(), It.IsAny<CancellationToken>())).Returns(ResolveAsync);
		ReferencesController controller = new ReferencesController(service.Object, Mock.Of<IBlobService>(), Mock.Of<IBlobIndex>(), Mock.Of<IPeerStatusService>(),
			Mock.Of<Serilog.IDiagnosticContext>(), null!, null!, resolver.Object, null!, Policies(), Mock.Of<IRequestHelper>(), s_tracer, NullLogger<ReferencesController>.Instance)
		{
			ControllerContext = new ControllerContext { HttpContext = new DefaultHttpContext() }
		};
		IActionResult result = await controller.GetReferencedBlobsAsync(s_ns, s_bucket, s_key);
		if (failure == 0)
		{
			Assert.IsInstanceOfType<OkObjectResult>(result);
		}
		else
		{
			Assert.IsInstanceOfType<BadRequestObjectResult>(result);
		}
		Assert.ThrowsExactly<ObjectDisposedException>(() => _ = contents.Stream);
	}

	[TestMethod]
	public async Task CancelledCleanupStillObservesStartedTrackingMaintenanceAsync()
	{
		using Meter meter = new Meter("ref-outcomes-test");
		using CancellationTokenSource cancellation = new CancellationTokenSource();
		await cancellation.CancelAsync();
		TaskCompletionSource trackedState = new(TaskCreationOptions.RunContinuationsAsynchronously);
		Mock<IReferencesStore> store = new Mock<IReferencesStore>();
		store.Setup(s => s.CleanupTrackedStateAsync()).Returns(trackedState.Task);
		store.Setup(s => s.GetRecordsAsync(It.IsAny<CancellationToken>())).Returns(Array.Empty<(NamespaceId, BucketId, RefId, DateTime)>().ToAsyncEnumerable());
		RefLastAccessCleanup cleanup = Cleanup(store.Object, Mock.Of<IRefService>(), Mock.Of<IBlobIndex>(), Mock.Of<IReplicationLog>(), meter, stats: false, replicate: false);
		Task<int> run = cleanup.Cleanup(cancellation.Token);
		Assert.IsFalse(run.IsCompleted, "The already-started tracking task must be observed before cancellation completes.");
		trackedState.SetResult();
		await Assert.ThrowsAsync<OperationCanceledException>(() => run);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task GalileoObservesComparisonWhenScyllaMissesOrFailsAsync(bool failure)
	{
		Mock<IReferencesStore> scylla = new Mock<IReferencesStore>();
		Mock<IReferencesStore> datastore = new Mock<IReferencesStore>(MockBehavior.Strict);
		Moq.Language.Flow.ISetup<IReferencesStore, Task<RefRecord?>> setup = scylla.Setup(s => s.TryGetAsync(s_ns, s_bucket, s_key, IReferencesStore.FieldFlags.None, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>()));
		if (failure)
		{
			setup.ThrowsAsync(new RemoteServiceException("unavailable", new TimeoutException()));
		}
		else
		{
			setup.ReturnsAsync((RefRecord?)null);
		}
		TaskCompletionSource<RefRecord?> comparison = new(TaskCreationOptions.RunContinuationsAsynchronously);
		datastore.Setup(s => s.TryGetAsync(s_ns, s_bucket, s_key, IReferencesStore.FieldFlags.None, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>())).Returns(comparison.Task);
		List<string> scheduledRepairs = new List<string>();
		await using GalileoTelemetryCapture telemetry = new();
		GalileoReferencesStore store = new(scylla.Object, datastore.Object, Options(new GalileoSettings { Repair = true, WriteOnly = false }), NullLogger<GalileoReferencesStore>.Instance, telemetry.Telemetry,
			(operation, _) =>
			{
				scheduledRepairs.Add(operation);
				return Task.CompletedTask;
			});
		Task<RefRecord?> read = store.TryGetAsync(s_ns, s_bucket, s_key, IReferencesStore.FieldFlags.None, IReferencesStore.OperationFlags.None);
		Assert.IsFalse(read.IsCompleted);
		comparison.SetResult(new RefRecord(s_ns, s_bucket, s_key, DateTime.UtcNow, [1], s_blob, true));
		if (failure)
		{
			await Assert.ThrowsExactlyAsync<RemoteServiceException>(() => read);
		}
		else
		{
			Assert.IsNull(await read);
		}
		Assert.AreEqual(0, scheduledRepairs.Count, "A Scylla miss or failure must not queue a background repair.");
		telemetry.AssertCounts("ref", s_ns.ToString(), 0, 0, 0, 0);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task StoreDeleteFailurePropagatesEvenWhenLookupMissesAsync(bool present)
	{
		using Meter meter = new Meter("ref-outcomes-test");
		Mock<IReferencesStore> store = new Mock<IReferencesStore>(MockBehavior.Strict);
		store.Setup(s => s.TryGetAsync(s_ns, s_bucket, s_key, IReferencesStore.FieldFlags.None,
			IReferencesStore.OperationFlags.BypassCache | IReferencesStore.OperationFlags.ThrowOnIncompleteState, It.IsAny<CancellationToken>()))
			.ReturnsAsync(present ? new RefRecord(s_ns, s_bucket, s_key, DateTime.UtcNow, [1], s_blob, true) : null);
		RemoteServiceException failure = new RemoteServiceException("Scylla unavailable", new TimeoutException());
		store.Setup(s => s.DeleteAsync(s_ns, s_bucket, s_key, It.IsAny<CancellationToken>())).ThrowsAsync(failure);
		ObjectService service = Service(store.Object, meter);
		RemoteServiceException observed = await Assert.ThrowsExactlyAsync<RemoteServiceException>(() => service.DeleteAsync(s_ns, s_bucket, s_key, CancellationToken.None));
		Assert.AreSame(failure, observed);
		store.Verify(s => s.DeleteAsync(s_ns, s_bucket, s_key, It.IsAny<CancellationToken>()), Times.Once);
	}

	[TestMethod]
	public async Task MissingRefCannotBeFinalizedAsync()
	{
		using Meter meter = new Meter("ref-outcomes-test");
		ObjectService service = Service(new MemoryReferencesStore(Policies()), meter);
		await Assert.ThrowsExactlyAsync<RefNotFoundException>(() => service.FinalizeAsync(s_ns, s_bucket, s_key, s_blob));
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	public async Task RegionalConsistencyHandlesRefsDisappearingBetweenReadsAsync(int missingAt)
	{
		Mock<IReferencesStore> store = new Mock<IReferencesStore>();
		store.Setup(s => s.GetRecordsWithoutAccessTimeAsync(It.IsAny<CancellationToken>())).Returns(new[] { (s_ns, s_bucket, s_key) }.ToAsyncEnumerable());
		Mock<IRefService> service = new Mock<IRefService>(MockBehavior.Strict);
		RefRecord record = new RefRecord(s_ns, s_bucket, s_key, DateTime.UtcNow, [1], s_blob, true);
		service.Setup(s => s.TryGetAsync(s_ns, s_bucket, s_key, It.IsAny<string[]>(), false, false, It.IsAny<CancellationToken>()))
			.ReturnsAsync(missingAt == 0 ? null : ((RefRecord Record, BlobContents? Blob)?)(record, null));
		if (missingAt != 0)
		{
			service.Setup(s => s.TryGetReferencedBlobsAsync(s_ns, s_bucket, s_key, It.IsAny<CancellationToken>()))
				.ReturnsAsync(missingAt == 1 ? null : new ReferenceResolutionResult(new[] { s_blob }, ReferenceResolutionSummary.Complete));
		}
		Mock<ILogger<RefStoreConsistencyCheckService>> logger = new Mock<ILogger<RefStoreConsistencyCheckService>>();
		await using RefStoreConsistencyCheckService check = new RefStoreConsistencyCheckService(
			Options(new ConsistencyCheckSettings { CheckRefStoreRegionalConsistency = true, RegionalConsistencyCheckNamespaces = new[] { s_ns.ToString() } }),
			Mock.Of<ILeaderElection>(l => l.IsThisInstanceLeader() == true), service.Object, Mock.Of<IBlobIndex>(), s_tracer,
			logger.Object, store.Object, Mock.Of<IPeerStatusService>(p => p.GetRegions() == Array.Empty<string>()));
		using FirstChanceCounter counter = new FirstChanceCounter();
		await check.RunConsistencyCheckAsync();
		Assert.AreEqual(0, counter.Count);
		service.Verify(s => s.TryGetReferencedBlobsAsync(s_ns, s_bucket, s_key, It.IsAny<CancellationToken>()), missingAt == 0 ? Times.Never : Times.Once);
		Assert.IsFalse(logger.Invocations.Any(i => i.Method.Name == "Log" && (LogLevel)i.Arguments[0] >= LogLevel.Warning));
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task LookupMetricsDistinguishRequestedCancellationAsync(bool requested)
	{
		using Meter meter = new Meter("ref-outcomes-test");
		using CancellationTokenSource cancellation = new CancellationTokenSource();
		if (requested)
		{
			await cancellation.CancelAsync();
		}
		List<string> outcomes = new List<string>();
		using MeterListener listener = new MeterListener();
		listener.InstrumentPublished = (instrument, owner) =>
		{
			if (instrument.Meter == meter && instrument.Name == "refs.outcomes")
			{
				owner.EnableMeasurementEvents(instrument);
			}
		};
		listener.SetMeasurementEventCallback<long>((_, _, tags, _) =>
		{
			foreach (KeyValuePair<string, object?> tag in tags)
			{
				if (tag.Key == "outcome")
				{
					outcomes.Add((string)tag.Value!);
				}
			}
		});
		listener.Start();
		OperationCanceledException failure = new OperationCanceledException(cancellation.Token);
		Mock<IReferencesStore> store = new Mock<IReferencesStore>(MockBehavior.Strict);
		store.Setup(s => s.TryGetAsync(s_ns, s_bucket, s_key, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, cancellation.Token)).ThrowsAsync(failure);
		ObjectService service = Service(store.Object, meter);
		OperationCanceledException observed = await Assert.ThrowsExactlyAsync<OperationCanceledException>(() => service.TryGetAsync(s_ns, s_bucket, s_key, cancellationToken: cancellation.Token));
		Assert.AreSame(failure, observed);
		CollectionAssert.AreEqual(new[] { requested ? "cancelled" : "failure" }, outcomes);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task UpstreamDeleteNoopsMissingRefsAndRetainsUnsupportedPresentDeletesAsync(bool present)
	{
		Mock<HttpMessageHandler> handler = new Mock<HttpMessageHandler>();
		using HttpMessageHandler ownedHandler = handler.Object;
		using HttpResponseMessage response = new HttpResponseMessage(present ? HttpStatusCode.OK : HttpStatusCode.NotFound)
		{
			Content = JsonContent.Create(new RefMetadataResponse(s_ns, s_bucket, s_key, s_blob, DateTime.UtcNow, true, null))
		};
		handler.Protected().Setup<Task<HttpResponseMessage>>("SendAsync", ItExpr.Is<HttpRequestMessage>(r => r.Method == HttpMethod.Get), ItExpr.IsAny<CancellationToken>()).ReturnsAsync(response);
		using HttpClient client = new HttpClient(ownedHandler, disposeHandler: false);
		IHttpClientFactory factory = Mock.Of<IHttpClientFactory>(f => f.CreateClient(It.IsAny<string>()) == client);
		UpstreamReferenceStore store = new UpstreamReferenceStore(Options(new UpstreamRelaySettings { ConnectionString = "http://upstream.test/" }), factory, Mock.Of<IServiceCredentials>());
		if (present)
		{
			await Assert.ThrowsExactlyAsync<NotImplementedException>(() => store.DeleteAsync(s_ns, s_bucket, s_key, CancellationToken.None));
		}
		else
		{
			Assert.IsFalse(await store.DeleteAsync(s_ns, s_bucket, s_key, CancellationToken.None));
		}
		handler.Protected().Verify("SendAsync", Times.Once(), ItExpr.Is<HttpRequestMessage>(r => r.Method == HttpMethod.Get), ItExpr.IsAny<CancellationToken>());
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task DeleteEndpointsReturnUnavailableForIncompleteStateAsync(int endpoint)
	{
		using Meter meter = new Meter("ref-outcomes-test");
		ServiceCollection services = new ServiceCollection();
		services.AddLogging();
		services.AddControllers();
		await using ServiceProvider provider = services.BuildServiceProvider();
		ControllerContext context = new ControllerContext { HttpContext = new DefaultHttpContext { RequestServices = provider } };
		Mock<IReferencesStore> store = new Mock<IReferencesStore>(MockBehavior.Strict);
		store.Setup(s => s.TryGetAsync(s_ns, s_bucket, It.IsAny<RefId>(), IReferencesStore.FieldFlags.None,
			IReferencesStore.OperationFlags.BypassCache | IReferencesStore.OperationFlags.ThrowOnIncompleteState, It.IsAny<CancellationToken>()))
			.ThrowsAsync(new PartitionStateIncompleteException(TableType.Ref, new KeyspaceId("test"), "prefix"));
		ObjectService service = Service(store.Object, meter);
		Mock<IBuildStore> builds = new Mock<IBuildStore>();
		CbObjectId buildId = CbObjectId.NewObjectId();
		CbObjectId partId = CbObjectId.NewObjectId();
		builds.Setup(b => b.GetBuildAsync(s_ns, s_bucket, buildId)).ReturnsAsync(new BuildRecord());
		builds.Setup(b => b.GetBuildPartsAsync(s_ns, s_bucket, buildId)).Returns((endpoint == 1 ? new[] { ("part", partId) } : Array.Empty<(string, CbObjectId)>()).ToAsyncEnumerable());
		builds.Setup(b => b.GetBuildAppendixesAsync(s_ns, s_bucket, buildId)).Returns(new[] { "appendix" }.ToAsyncEnumerable());
		IActionResult result;
		if (endpoint == 0)
		{
			ReferencesController controller = new ReferencesController(service, Mock.Of<IBlobService>(), Mock.Of<IBlobIndex>(), Mock.Of<IPeerStatusService>(),
				Mock.Of<Serilog.IDiagnosticContext>(), null!, null!, Mock.Of<IReferenceResolver>(), null!, Policies(), Mock.Of<IRequestHelper>(), s_tracer, NullLogger<ReferencesController>.Instance)
			{
				ControllerContext = context
			};
			result = await controller.DeleteAsync(s_ns, s_bucket, s_key);
		}
		else
		{
			BuildsController controller = new BuildsController(service, Mock.Of<IBlobService>(), Mock.Of<IBlockStore>(), builds.Object, Mock.Of<IBlobIndex>(),
				Mock.Of<IReferenceResolver>(), Mock.Of<Serilog.IDiagnosticContext>(), null!, null!, null!, Policies(), Mock.Of<IRequestHelper>(), s_tracer,
				NullLogger<BuildsController>.Instance, Options(new BuildsSettings { EnableAuditLog = false }))
			{
				ControllerContext = context
			};
			result = endpoint == 3
				? await controller.DeleteAppendixFileAsync(s_ns, s_bucket, buildId, "appendix")
				: await controller.DeleteBuildAsync(s_ns, s_bucket, buildId);
		}
		Assert.IsInstanceOfType<ObjectResult>(result);
		Assert.AreEqual(StatusCodes.Status503ServiceUnavailable, ((ObjectResult)result).StatusCode);
		store.Verify(s => s.DeleteAsync(It.IsAny<NamespaceId>(), It.IsAny<BucketId>(), It.IsAny<RefId>(), It.IsAny<CancellationToken>()), Times.Never);
		builds.Verify(b => b.DeleteBuild(s_ns, s_bucket, buildId), Times.Never);
		builds.Verify(b => b.DeleteBuildAppendixAsync(s_ns, s_bucket, buildId, It.IsAny<string>()), Times.Never);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task CleanupRetainsFaultsWhenOtherTaskFailsOrIsCancelledAsync(bool cancelEnumeration)
	{
		using Meter meter = new Meter("ref-outcomes-test");
		using CancellationTokenSource cancellation = new CancellationTokenSource();
		if (cancelEnumeration)
		{
			await cancellation.CancelAsync();
		}
		RemoteServiceException iterationFailure = new RemoteServiceException("enumeration failed", new TimeoutException());
		RemoteServiceException trackingFailure = new RemoteServiceException("tracking failed", new TimeoutException());
		Mock<IReferencesStore> store = new Mock<IReferencesStore>();
		store.Setup(s => s.GetRecordsAsync(It.IsAny<CancellationToken>())).Returns(EnumerateAsync(true));
		store.Setup(s => s.CleanupTrackedStateAsync()).Returns(Task.FromException(trackingFailure));
		Mock<ILogger<RefLastAccessCleanup>> logger = new Mock<ILogger<RefLastAccessCleanup>>();
		RefLastAccessCleanup cleanup = new RefLastAccessCleanup(Options(new GCSettings()), Options(new UnrealCloudDDCSettings()),
			store.Object, Mock.Of<IRefService>(), Mock.Of<IBlobIndex>(), Mock.Of<IRefService>(), Mock.Of<IReplicationLog>(), Policies(), meter, s_tracer, logger.Object);
		RemoteServiceException observed = await Assert.ThrowsExactlyAsync<RemoteServiceException>(() => cleanup.Cleanup(cancellation.Token));
		if (cancelEnumeration)
		{
			Assert.AreSame(trackingFailure, observed, "Cancellation must not hide a real tracking failure.");
		}
		else
		{
			AggregateException[] logged = logger.Invocations.Where(i => i.Method.Name == "Log").Select(i => i.Arguments[3]).OfType<AggregateException>().ToArray();
			Assert.AreEqual(1, logged.Length);
			CollectionAssert.AreEquivalent(new Exception[] { iterationFailure, trackingFailure }, logged[0].InnerExceptions.ToArray());
		}

		async IAsyncEnumerable<(NamespaceId, BucketId, RefId, DateTime)> EnumerateAsync(bool fail)
		{
			await Task.Yield();
			if (fail)
			{
				throw iterationFailure;
			}
			yield break;
		}
	}

	private static ObjectService Service(IReferencesStore store, Meter meter, IBlobIndex? index = null) => new ObjectService(
		new RequestTiming(), store, Mock.Of<IBlobService>(), Mock.Of<IReferenceResolver>(), Mock.Of<IReplicationLog>(), index ?? Mock.Of<IBlobIndex>(),
		Mock.Of<ILastAccessTracker<LastAccessRecord>>(), s_tracer, Options(new UnrealCloudDDCSettings()), meter);

	private static RefLastAccessCleanup Cleanup(IReferencesStore store, IRefService service, IBlobIndex index, IReplicationLog replication, Meter meter, bool stats, bool replicate) => new RefLastAccessCleanup(
		Options(new GCSettings { WriteDeleteToReplicationLog = replicate }), Options(new UnrealCloudDDCSettings { EnableBucketStatsTracking = stats }),
		store, service, index, service, replication, Policies(), meter, s_tracer, NullLogger<RefLastAccessCleanup>.Instance);

	private static INamespacePolicyResolver Policies() => Mock.Of<INamespacePolicyResolver>(p => p.GetPoliciesForNs(s_ns) == new NamespacePolicy { GcMethod = NamespacePolicy.StoragePoolGCMethod.LastAccess });
	private static IOptionsMonitor<T> Options<T>(T settings) where T : class => Mock.Of<IOptionsMonitor<T>>(s => s.CurrentValue == settings);

	private sealed class FirstChanceCounter : IDisposable
	{
		private int _count;
		public int Count => Volatile.Read(ref _count);
		public FirstChanceCounter() => AppDomain.CurrentDomain.FirstChanceException += OnException;
		public void Dispose() => AppDomain.CurrentDomain.FirstChanceException -= OnException;
		private void OnException(object? sender, FirstChanceExceptionEventArgs args)
		{
			if (args.Exception is RefNotFoundException)
			{
				Interlocked.Increment(ref _count);
			}
		}
	}
}
