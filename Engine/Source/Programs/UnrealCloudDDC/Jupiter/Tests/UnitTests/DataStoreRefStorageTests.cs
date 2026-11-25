// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Serialization;
using Jupiter.Common;
using Jupiter.Common.Implementation;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry.Trace;
using StackExchange.Redis;

namespace Jupiter.Tests.Unit;

[TestClass]
[DoNotParallelize]
public class DataStoreRefStorageTests
{
	private static readonly NamespaceId Ns = new("ref-storage");
	private static readonly BucketId Bucket = new("bucket");
	private static readonly RefId Ref = RefId.FromName("key");
	private static readonly DataStorePartitionKey Key = DataStoreRefRecord.GetPartitionKey(Ref);
	private static DataStoreRefRecord Record(bool finalized = false) => new(BlobId.FromBlob(new byte[] { 1 }), new byte[] { 1 })
	{
		Metadata = DataStoreMergeMetadata.CreateMutation(DateTime.UtcNow.AddDays(-8), isFinalized: finalized),
	};
	private static DataStoreRefRecord Tombstone() => new()
	{
		Blob = Array.Empty<byte>(), Metadata = DataStoreMergeMetadata.CreateMutation(DateTime.UtcNow, isDeleted: true),
	};

	[TestMethod]
	[DataRow(0, false)]
	[DataRow(0, true)]
	[DataRow(1, false)]
	[DataRow(1, true)]
	[DataRow(2, false)]
	[DataRow(2, true)]
	[DataRow(3, false)]
	[DataRow(3, true)]
	public async Task ExplicitRefreshRequiresCompleteStateForMissingOrDeletedRecordsAsync(int engine, bool degraded)
	{
		foreach (DataStoreSegmentId segment in new[] { new DataStoreSegmentId(0, 1, 1, 1), DataStoreSegmentId.NewId() })
		{
			foreach (bool deleted in new[] { false, true })
			{
				await using Fixture fixture = new Fixture(engine);
				fixture.Settings.RefMergeWritesEnabled = true;
				fixture.SkipSegment = degraded;
				if (deleted)
				{
					fixture.Entries.Add((segment, Key, DataStoreRefRecord.Serialize(Tombstone())));
				}
				if (degraded)
				{
					await Assert.ThrowsExactlyAsync<PartitionStateIncompleteException>(() => fixture.Partition.EnsureRefreshAsync(Key, default));
				}
				else
				{
					await fixture.Partition.EnsureRefreshAsync(Key, default);
				}
				Assert.AreEqual(degraded, fixture.Partition.IsDegraded);
				Assert.IsNull(await fixture.ReadAsync(), "Ordinary reads must retain their best-effort miss behavior.");
				Assert.AreEqual(0, fixture.Appends.Count);
			}
		}
	}

	[TestMethod]
	[DataRow(0, false)]
	[DataRow(0, true)]
	[DataRow(1, false)]
	[DataRow(1, true)]
	[DataRow(2, false)]
	[DataRow(2, true)]
	[DataRow(3, false)]
	[DataRow(3, true)]
	public async Task ExplicitRefreshPreservesVisibleRecordsInIncompletePartitionsAsync(int engine, bool degraded)
	{
		foreach (bool fresh in new[] { false, true })
		{
			foreach (bool finalized in new[] { false, true })
			{
				await using Fixture fixture = new Fixture(engine);
				fixture.Settings.RefMergeWritesEnabled = true;
				fixture.SkipSegment = degraded;
				DataStoreSegmentId segment = fresh ? DataStoreSegmentId.NewId() : new DataStoreSegmentId(0, 1, 1, 1);
				fixture.Entries.Add((segment, Key, DataStoreRefRecord.Serialize(Record(finalized))));
				int callbacks = 0;
				fixture.OnWritten = (_, _) =>
				{
					callbacks++;
					return Task.CompletedTask;
				};
				await fixture.Partition.EnsureRefreshAsync(Key, default);
				Assert.AreEqual(degraded, fixture.Partition.IsDegraded);
				Assert.AreEqual(!fresh && finalized ? 1 : 0, callbacks);
				Assert.AreEqual(callbacks, fixture.Appends.Count);
				Assert.IsNotNull(await fixture.Partition.ReadWithoutRefreshAsync(Key, default));
			}
		}
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task RemoteRefreshFailureDoesNotHideResidentRefAsync(int engine)
	{
		await using Fixture fixture = new(engine);
		fixture.Settings.RefMergeWritesEnabled = true;
		fixture.Entries.Add((new DataStoreSegmentId(0, 1, 1, 1), Key, DataStoreRefRecord.Serialize(Record(true))));
		fixture.OnWritten = (_, _) => Task.FromException(new RemoteServiceException("Remote Blob refresh failed."));
		await Assert.ThrowsExactlyAsync<RemoteServiceException>(() => fixture.Table.FindAsync(KeyspaceId.FromNamespace(Ns), Bucket.ToString(), Key));
		fixture.OnWritten = (_, _) => Task.CompletedTask;
		Assert.IsTrue((await fixture.Table.FindAsync(KeyspaceId.FromNamespace(Ns), Bucket.ToString(), Key)).Found);
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task OperationResultsPreserveProjectionAndPayloadLifetimeAsync(int engine)
	{
		await using Fixture fixture = new Fixture(engine);
		DataStoreRefRecord record = Record();
		fixture.Entries.Add((DataStoreSegmentId.NewId(), Key, DataStoreRefRecord.Serialize(record)));
		await fixture.Partition.EnsureHydrationAsync(default);
		int reads = 0;
		fixture.Storage.BeforeRead = () => reads++;
		DataStoreRecordView projection = await fixture.Table.FindAsync(KeyspaceId.FromNamespace(Ns), Bucket.ToString(), Key, includePayload: false);
		Assert.IsTrue(projection.Found);
		Assert.IsFalse(projection.IsFinalized);
		Assert.AreEqual(0, reads, "Metadata reads must not load paged payloads through the operation adapter.");
		if (engine == 3)
		{
			Assert.IsNull(projection.Payload);
			Assert.AreEqual(DataStoreRefRecord.PayloadHeaderLength, projection.Header.Length);
		}
		DataStoreRecordView complete = await fixture.Table.FindAsync(KeyspaceId.FromNamespace(Ns), Bucket.ToString(), Key);
		await fixture.Table.DeleteAsync(KeyspaceId.FromNamespace(Ns), Bucket.ToString(), Key, default);
		Assert.IsFalse((await fixture.Table.FindAsync(KeyspaceId.FromNamespace(Ns), Bucket.ToString(), Key)).Found);
		complete.AsObject(out DataStoreRefRecord decoded);
		Assert.AreEqual(record.Metadata, decoded.Metadata);
		CollectionAssert.AreEqual(record.Blob, decoded.Blob);
		if (engine == 3)
		{
			Assert.AreEqual(record.BlobHash, DataStoreRefRecord.DeserializeMetadata(projection.Header.Span, projection.SerializedLength).BlobHash);
		}
	}

	[TestMethod]
	[DataRow(0, false)]
	[DataRow(1, false)]
	[DataRow(2, false)]
	[DataRow(3, false)]
	[DataRow(0, true)]
	[DataRow(1, true)]
	[DataRow(2, true)]
	[DataRow(3, true)]
	public async Task FinalizeRequiresTheObservedHashAndAnExistingRecordAsync(int engine, bool native)
	{
		await using Fixture fixture = new(engine);
		fixture.Settings.RefMergeWritesEnabled = native;
		DataStoreRefRecord original = Record();
		BlobId hash = BlobId.FromIoHash(original.BlobHash);
		Assert.AreEqual("value not available when finalizing", (await Assert.ThrowsExactlyAsync<Exception>(() => fixture.References.FinalizeAsync(Ns, Bucket, Ref, hash))).Message);
		await fixture.PutAsync(original, false);
		DataStoreRefRecord before = fixture.LastRecord();
		int appends = fixture.Appends.Count;
		await Assert.ThrowsExactlyAsync<ObjectHashMismatchException>(() => fixture.References.FinalizeAsync(Ns, Bucket, Ref, BlobId.FromBlob(new byte[] { 2 })));
		Assert.AreEqual(appends, fixture.Appends.Count);
		Assert.IsFalse((await fixture.ReadAsync())!.Value.IsFinalized);
		Assert.IsTrue((await fixture.References.FinalizeAsync(Ns, Bucket, Ref, hash)).IsComplete);
		Assert.IsTrue((await fixture.ReadAsync())!.Value.IsFinalized);
		Assert.AreEqual(before.Metadata.MutationId, fixture.LastRecord().Metadata.MutationId);
		Assert.AreEqual(before.Metadata.FreshnessUtcTicks, fixture.LastRecord().Metadata.FreshnessUtcTicks);
		await fixture.References.DeleteAsync(Ns, Bucket, Ref);
		appends = fixture.Appends.Count;
		Assert.AreEqual("value not available when finalizing", (await Assert.ThrowsExactlyAsync<Exception>(() => fixture.References.FinalizeAsync(Ns, Bucket, Ref, hash))).Message);
		Assert.AreEqual(appends, fixture.Appends.Count);
	}

	[TestMethod]
	[DataRow(0, false)]
	[DataRow(1, false)]
	[DataRow(2, false)]
	[DataRow(3, false)]
	[DataRow(0, true)]
	[DataRow(1, true)]
	[DataRow(2, true)]
	[DataRow(3, true)]
	public async Task GalileoRepairsAConflictingPutAfterFinalizationAsync(int engine, bool native)
	{
		await using Fixture fixture = new(engine);
		await using GalileoTelemetryCapture telemetry = new();
		fixture.Settings.RefMergeWritesEnabled = native;
		DataStoreRefRecord original = Record();
		await fixture.PutAsync(original, false);
		MemoryReferencesStore primary = new(Mock.Of<INamespacePolicyResolver>(r => r.GetPoliciesForNs(Ns) == new NamespacePolicy()));
		Func<Task>? repair = null;
		GalileoReferencesStore galileo = new(primary, fixture.References,
			Mock.Of<IOptionsMonitor<GalileoSettings>>(o => o.CurrentValue == new GalileoSettings { Repair = true }),
			NullLogger<GalileoReferencesStore>.Instance, telemetry.Telemetry, (_, callback) =>
			{
				repair = callback;
				return Task.CompletedTask;
			});
		byte[] payload = [2, 3, 4];
		BlobId hash = BlobId.FromBlob(payload);
		await galileo.PutAsync(Ns, Bucket, Ref, hash, payload, false);
		Assert.AreEqual(original.BlobHash, fixture.LastRecord().BlobHash, "The conflicting secondary PUT must not replace the resident payload.");
		int appends = fixture.Appends.Count;
		Assert.IsTrue((await galileo.FinalizeAsync(Ns, Bucket, Ref, hash)).IsComplete);
		Assert.AreEqual(appends, fixture.Appends.Count, "Rejected finalization must not write before repair runs.");
		Assert.IsFalse((await fixture.ReadAsync())!.Value.IsFinalized);
		Assert.IsNotNull(repair);
		await repair();
		RefRecord? repaired = await fixture.References.TryGetAsync(Ns, Bucket, Ref, IReferencesStore.FieldFlags.IncludePayload, IReferencesStore.OperationFlags.BypassCache);
		Assert.IsNotNull(repaired);
		Assert.AreEqual(hash, repaired.BlobIdentifier);
		CollectionAssert.AreEqual(payload, repaired.InlinePayload);
		Assert.IsTrue(repaired.IsFinalized);
		telemetry.AssertCounts("ref", Ns.ToString(), 1, 1, 1, 0);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task FinalizeRejectsARefChangedDuringDependencyResolutionAsync(bool deleted)
	{
		await using Fixture fixture = new(3);
		fixture.Settings.RefMergeWritesEnabled = true;
		CbObject payload = CbObject.Build(writer => writer.WriteBinaryAttachment("attachment", Record().BlobHash));
		DataStoreRefRecord original = new(BlobId.FromBlob(payload.GetView().ToArray()), payload.GetView().ToArray());
		await fixture.PutAsync(original, false);
		DataStoreRefRecord replacement = Record();
		async IAsyncEnumerable<ReferenceResolutionItem> ResolveAsync()
		{
			if (deleted)
			{
				await fixture.References.DeleteAsync(Ns, Bucket, Ref);
			}
			else
			{
				await fixture.PutAsync(replacement, false, true);
			}
			yield return ReferenceResolutionItem.Found(BlobId.FromIoHash(replacement.BlobHash));
		}
		Mock<IReferenceResolver> resolver = new();
		resolver.Setup(r => r.ResolveReferencesAsync(Ns, It.IsAny<CbObject>(), It.IsAny<CancellationToken>())).Returns(ResolveAsync);
		UnrealCloudDDCSettings settings = new() { EnableBucketStatsTracking = false, RefFinalizeResolveMaxParallel = 1 };
		using Meter meter = new("finalize-race");
		ObjectService service = new(new RequestTiming(), fixture.References, Mock.Of<IBlobService>(), resolver.Object,
			Mock.Of<IReplicationLog>(), Mock.Of<IBlobIndex>(), Mock.Of<ILastAccessTracker<LastAccessRecord>>(),
			TracerProvider.Default.GetTracer("finalize-race"), Mock.Of<IOptionsMonitor<UnrealCloudDDCSettings>>(o => o.CurrentValue == settings), meter);
		BlobId hash = BlobId.FromIoHash(original.BlobHash);
		if (deleted)
		{
			Assert.AreEqual("value not available when finalizing", (await Assert.ThrowsExactlyAsync<Exception>(() => service.FinalizeAsync(Ns, Bucket, Ref, hash))).Message);
			Assert.IsNull(await fixture.ReadAsync());
		}
		else
		{
			await Assert.ThrowsExactlyAsync<ObjectHashMismatchException>(() => service.FinalizeAsync(Ns, Bucket, Ref, hash));
			Assert.AreEqual(replacement.BlobHash, fixture.LastRecord().BlobHash);
			Assert.IsFalse((await fixture.ReadAsync())!.Value.IsFinalized);
		}
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task ImportsDoNotRunUseCallbacksButAnEligibleReadDoesAsync(int engine)
	{
		await using Fixture fixture = new(engine);
		fixture.Settings.RefMergeWritesEnabled = true;
		DataStoreRefRecord original = Record(true);
		fixture.Entries.Add((new DataStoreSegmentId(0, 1, 1, 1), Key, DataStoreRefRecord.Serialize(original)));
		int callbacks = 0;
		fixture.OnWritten = (_, _) =>
		{
			callbacks++;
			return Task.CompletedTask;
		};
		Assert.AreEqual(DataStoreMergeOutcome.NoOp, await fixture.Partition.MergeAsync(Key, original, default));
		Assert.AreEqual(0, callbacks);
		Assert.AreEqual(0, fixture.Appends.Count);
		await fixture.ReadAsync();
		Assert.AreEqual(1, callbacks);
		DataStoreRefRecord refreshed = fixture.LastRecord();
		Assert.AreEqual(original.Metadata.MutationId, refreshed.Metadata.MutationId);
		Assert.IsTrue(refreshed.Metadata.FreshnessUtcTicks > original.Metadata.FreshnessUtcTicks);
		await fixture.ReadAsync();
		Assert.AreEqual(1, callbacks, "A fresh record must not repeat dependency keepalive.");
		DataStoreRefRecord replacement = original with { Metadata = DataStoreMergeMetadata.CreateMutation(DateTime.UtcNow, isFinalized: true) };
		Assert.AreEqual(DataStoreMergeOutcome.Updated, await fixture.Partition.MergeAsync(Key, replacement, default));
		Assert.AreEqual(1, callbacks, "A changed import must not run genuine-use dependency callbacks either.");
		Assert.AreEqual(replacement.Metadata, fixture.LastRecord().Metadata);
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task ExplicitWritesFinalizeDeleteAndRecreateAsync(int engine)
	{
		await using Fixture fixture = new(engine);
		Assert.IsFalse(fixture.Settings.RefMergeWritesEnabled);
		DataStoreRefRecord original = Record();
		await fixture.PutAsync(original, false);
		CollectionAssert.AreEqual(DataStoreRefRecord.Serialize(new DataStoreRefRecord(BlobId.FromIoHash(original.BlobHash), original.Blob)), fixture.Appends.Last());
		await fixture.References.DeleteAsync(Ns, Bucket, Ref);
		Assert.AreEqual(0, fixture.Appends.Last().Length);
		fixture.Settings.RefMergeWritesEnabled = true;
		await fixture.PutAsync(original, false);
		DataStoreRefRecord first = fixture.LastRecord();
		Assert.IsFalse(first.Metadata.IsLegacy);
		await fixture.References.FinalizeAsync(Ns, Bucket, Ref, BlobId.FromIoHash(original.BlobHash));
		DataStoreRefRecord finalized = fixture.LastRecord();
		Assert.AreEqual(first.Metadata.MutationId, finalized.Metadata.MutationId);
		Assert.AreEqual(first.Metadata.FreshnessUtcTicks, finalized.Metadata.FreshnessUtcTicks);
		Assert.IsTrue(finalized.Metadata.IsFinalized);
		await fixture.PutAsync(original, false);
		DataStoreRefRecord identical = fixture.LastRecord();
		Assert.AreNotEqual(first.Metadata.MutationId, identical.Metadata.MutationId);
		Assert.IsTrue(identical.Metadata.IsFinalized);
		DataStoreRefRecord replacement = new(BlobId.FromBlob(new byte[] { 2 }), new byte[] { 2 });
		int beforeRejected = fixture.Appends.Count;
		await Assert.ThrowsExactlyAsync<RefAlreadyExistsException>(() => fixture.PutAsync(replacement, false));
		Assert.AreEqual(beforeRejected, fixture.Appends.Count);
		await fixture.PutAsync(replacement, false, true);
		Assert.IsTrue(fixture.LastRecord().Metadata.IsFinalized);
		await fixture.References.DeleteAsync(Ns, Bucket, Ref);
		DataStoreRefRecord deleted = fixture.LastRecord();
		Assert.IsTrue(deleted.Metadata.IsDeleted);
		Assert.IsFalse(deleted.Metadata.IsFinalized);
		Assert.AreNotEqual(identical.Metadata.MutationId, deleted.Metadata.MutationId);
		Assert.IsNull(await fixture.ReadAsync());
		Assert.AreEqual(0, await fixture.Partition.EnumerateKeysAsync(default).CountAsync());
		Assert.AreEqual(0, await fixture.Partition.EnumerateRecordsAsync(default).CountAsync());
		await fixture.PutAsync(original, false);
		Assert.IsFalse(fixture.LastRecord().Metadata.IsFinalized);
		Assert.IsNotNull(await fixture.ReadAsync());
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task NativeStateSurvivesColdIncrementalAndDiskReplayAsync(int engine)
	{
		await using Fixture fixture = new(engine);
		DataStoreRefRecord original = Record();
		fixture.Entries.Add((DataStoreSegmentId.NewId(), Key, DataStoreRefRecord.Serialize(original)));
		DataStorePartitionValue loaded = (await fixture.ReadAsync())!.Value;
		Assert.IsFalse(loaded.IsFinalized, "Replay must not invent native finalization.");
		loaded.AsObject(out DataStoreRefRecord decoded);
		Assert.AreEqual(original.Metadata, decoded.Metadata);
		Assert.AreEqual(0, fixture.Appends.Count);
		DataStoreRefRecord deleted = Tombstone();
		DataStoreSegmentId segment = DataStoreSegmentId.NewId();
		fixture.Entries.Add((segment, Key, DataStoreRefRecord.Serialize(deleted)));
		await fixture.Partition.IncrementallyHydrateAsync(segment, default);
		Assert.IsNull(await fixture.ReadAsync());
		await fixture.Partition.RunGarbageCollectionAsync(default);
		Assert.IsTrue(await fixture.Partition.RebuildIfPendingAsync(default));
		Assert.IsNull(await fixture.ReadAsync());
		Assert.AreEqual(0, await fixture.Partition.EnumerateKeysAsync(default).CountAsync());
		Assert.IsFalse(fixture.Partition.IsEmpty, "Native tombstones must remain available for future merge comparisons.");
		Assert.AreEqual(0, fixture.Appends.Count);
		Assert.IsTrue(await fixture.Partition.TryDehydrateIfIdleAsync(TimeSpan.Zero, default));
		Assert.IsNull(await fixture.ReadAsync());
		segment = DataStoreSegmentId.NewId();
		fixture.Entries.Add((segment, Key, DataStoreRefRecord.Serialize(Record(true))));
		await fixture.Partition.IncrementallyHydrateAsync(segment, default);
		PartitionReadResult recreated = await fixture.Partition.FindRecordAsync(Key, false, false, false, default);
		Assert.IsTrue(recreated.Metadata?.IsFinalized ?? recreated.Value!.Value.IsFinalized);
		Assert.AreEqual(0, fixture.Appends.Count);
		Assert.AreEqual(24, DataStoreRefRecord.PayloadHeaderLength);
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task RedisCarriesNativeFlagsWithoutLocalStateAsync(int engine)
	{
		await using Fixture fixture = new(engine);
		fixture.Recent = DataStoreRefRecord.Serialize(Record(true));
		Assert.IsTrue((await fixture.ReadAsync(true))!.Value.IsFinalized);
		await fixture.Partition.InsertAsync(Key, Record(true), true, default);
		fixture.Recent = DataStoreRefRecord.Serialize(Record(false));
		Assert.IsFalse((await fixture.ReadAsync(true))!.Value.IsFinalized);
		PartitionReadResult metadata = await fixture.Partition.FindRecordAsync(Key, true, false, false, default);
		Assert.IsFalse(metadata.Metadata?.IsFinalized ?? metadata.Value!.Value.IsFinalized);
		fixture.Recent = DataStoreRefRecord.Serialize(Tombstone());
		Assert.IsNull(await fixture.ReadAsync(true));
		Assert.IsFalse((await fixture.Partition.FindRecordAsync(Key, true, false, false, default)).Found);
		fixture.Recent = Array.Empty<byte>();
		Assert.IsNull(await fixture.ReadAsync(true));
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task MalformedMetadataCannotBePublishedByReplayOrRedisAsync(int engine)
	{
		await using Fixture fixture = new(engine);
		byte[] malformed = DataStoreRefRecord.Serialize(Record());
		malformed[24] = 2; // Unknown metadata version; ordinary length prefix is valid.
		fixture.Entries.Add((DataStoreSegmentId.NewId(), Key, malformed));
		await Assert.ThrowsExactlyAsync<InvalidDataException>(() => fixture.Partition.EnsureHydrationAsync(default));
		Assert.IsFalse(fixture.Partition.IsHydrated);
		fixture.Entries.Clear();
		await fixture.Partition.EnsureHydrationAsync(default);
		fixture.Recent = malformed;
		await Assert.ThrowsExactlyAsync<InvalidDataException>(() => fixture.ReadAsync(true));
		fixture.Recent = malformed[..30];
		await Assert.ThrowsExactlyAsync<InvalidDataException>(() => fixture.ReadAsync(true));
	}

	[TestMethod]
	[DataRow(0, false, false)]
	[DataRow(0, false, true)]
	[DataRow(0, true, false)]
	[DataRow(0, true, true)]
	[DataRow(1, false, false)]
	[DataRow(1, false, true)]
	[DataRow(1, true, false)]
	[DataRow(1, true, true)]
	[DataRow(2, false, false)]
	[DataRow(2, false, true)]
	[DataRow(2, true, false)]
	[DataRow(2, true, true)]
	[DataRow(3, false, false)]
	[DataRow(3, false, true)]
	[DataRow(3, true, false)]
	[DataRow(3, true, true)]
	public async Task ForegroundRefreshRetriesFailedDependenciesWithoutAppendingAsync(int engine, bool throughRead, bool replayAttempt)
	{
		await using Fixture fixture = new(engine);
		fixture.Settings.RefMergeWritesEnabled = true;
		DataStoreRefRecord original = Record(true);
		fixture.Entries.Add((new DataStoreSegmentId(0, 1, 1, 1), Key, DataStoreRefRecord.Serialize(original)));
		int callbacks = 0;
		fixture.OnWritten = (_, _) => ++callbacks == 1 ? Task.FromException(new IOException("Dependency refresh failed.")) : Task.CompletedTask;
		try
		{
			if (throughRead)
			{
				await fixture.ReadAsync();
			}
			else
			{
				await fixture.Partition.EnsureRefreshAsync(Key, default);
			}
		}
		catch (IOException)
		{
			// Paged reads and explicit refreshes propagate the callback error; resident reads return a miss.
		}
		Assert.AreEqual(1, callbacks);
		Assert.AreEqual(0, fixture.Appends.Count);
		Assert.IsNull(fixture.Recent);
		if (replayAttempt)
		{
			await fixture.Partition.IncrementallyHydrateAsync(fixture.Entries[0].Segment, default);
		}
		Assert.IsNotNull(await fixture.ReadAsync(consistent: true));
		Assert.AreEqual(2, callbacks, "Failed dependencies must remain due for retry, including after replay.");
		Assert.AreEqual(1, fixture.Appends.Count);
		DataStoreRefRecord refreshed = fixture.LastRecord();
		Assert.AreEqual(original.Metadata.MutationId, refreshed.Metadata.MutationId);
		Assert.IsTrue(refreshed.Metadata.FreshnessUtcTicks > original.Metadata.FreshnessUtcTicks);
		CollectionAssert.AreEqual(fixture.Appends[0], fixture.Recent!);
		await fixture.ReadAsync(consistent: true);
		Assert.AreEqual(2, callbacks, "A successful refresh must not repeat its dependency callback.");
	}

	[TestMethod]
	public async Task PagedKeyEnumerationUsesFinalizationToAvoidEmptyLivePayloadReadsAsync()
	{
		await using Fixture fixture = new(3);
		DataStoreRefRecord finalized = Record(true) with { Blob = Array.Empty<byte>() };
		DataStoreRefRecord unfinalized = Record() with { Blob = Array.Empty<byte>() };
		DataStorePartitionKey other = DataStoreRefRecord.GetPartitionKey(RefId.FromName("unfinalized"));
		DataStorePartitionKey deleted = DataStoreRefRecord.GetPartitionKey(RefId.FromName("deleted"));
		DataStoreSegmentId segment = DataStoreSegmentId.NewId();
		fixture.Entries.Add((segment, Key, DataStoreRefRecord.Serialize(finalized)));
		fixture.Entries.Add((segment, other, DataStoreRefRecord.Serialize(unfinalized)));
		fixture.Entries.Add((segment, deleted, DataStoreRefRecord.Serialize(Tombstone())));
		await fixture.Partition.EnsureHydrationAsync(default);
		int reads = 0;
		fixture.Storage.BeforeRead = () => Interlocked.Increment(ref reads);
		DataStorePartitionKey[] keys = await fixture.Partition.EnumerateKeysAsync(default).ToArrayAsync();
		CollectionAssert.AreEquivalent(new[] { Key, other }, keys);
		Assert.AreEqual(2, reads, "Only the unfinalized live record and tombstone need their 46-byte records read.");
		reads = 0;
		PartitionReadResult metadata = await fixture.Partition.FindRecordAsync(Key, false, false, false, default);
		Assert.IsNotNull(metadata.Metadata);
		Assert.AreEqual(0, reads, "A finalized live record's metadata is already resident.");
		Assert.AreEqual(0L, fixture.Storage.Statistics.ResidentBytes);
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task RefreshRetryReusesMetadataAndDoesNotWarmPagedPayloadAsync(int engine)
	{
		await using Fixture fixture = new Fixture(engine, background: true);
		DataStoreRefRecord original = Record(true);
		fixture.Entries.Add((new DataStoreSegmentId(0, 1, 1, 1), Key, DataStoreRefRecord.Serialize(original)));
		await fixture.Partition.FindRecordAsync(Key, false, false, false, default);
		List<DataStoreRefRecord> attempts = new List<DataStoreRefRecord>();
		fixture.OnWritten = (record, _) =>
		{
			attempts.Add(record);
			return attempts.Count == 1 ? Task.FromException(new IOException("Dependency refresh failed.")) : Task.CompletedTask;
		};
		await fixture.Refreshes.StartAsync(default);
		await fixture.Refreshes.DrainAsync(default).WaitAsync(TimeSpan.FromSeconds(15));
		Assert.AreEqual(2, attempts.Count);
		Assert.AreEqual(1, fixture.Appends.Count);
		CollectionAssert.AreEqual(DataStoreRefRecord.Serialize(attempts[0]), DataStoreRefRecord.Serialize(attempts[1]));
		CollectionAssert.AreEqual(DataStoreRefRecord.Serialize(attempts[1]), fixture.Appends[0]);
		DataStoreRefRecord refreshed = fixture.LastRecord();
		Assert.AreEqual(original.Metadata.MutationId, refreshed.Metadata.MutationId);
		Assert.IsTrue(refreshed.Metadata.FreshnessUtcTicks > original.Metadata.FreshnessUtcTicks);
		Assert.AreEqual(0L, fixture.Storage.Statistics.ResidentBytes);
	}

	[TestMethod]
	[DataRow(2, 1)]
	[DataRow(2, 2)]
	[DataRow(3, 1)]
	[DataRow(3, 2)]
	public async Task RecentStateFailureDuringRefreshIsNotReportedAsMissingAsync(int engine, int failedRead)
	{
		await using Fixture fixture = new Fixture(engine);
		DataStoreRefRecord record = Record(true);
		byte[] payload = DataStoreRefRecord.Serialize(record);
		fixture.Entries.Add((new DataStoreSegmentId(0, 1, 1, 1), Key, payload));
		RedisException failure = new RedisException("Recent state is unavailable.");
		int reads = 0, callbacks = 0;
		fixture.ReadRecent = () => ++reads == failedRead ? Task.FromException<byte[]?>(failure) : Task.FromResult<byte[]?>(payload);
		fixture.OnWritten = (_, _) =>
		{
			callbacks++;
			return Task.CompletedTask;
		};
		RemoteServiceException exception = await Assert.ThrowsExactlyAsync<RemoteServiceException>(() => fixture.ReadAsync());
		Assert.AreSame(failure, exception.InnerException);
		Assert.AreEqual(failedRead, reads);
		Assert.AreEqual(failedRead - 1, callbacks);
		Assert.AreEqual(0, fixture.Appends.Count);
		CollectionAssert.AreEqual(payload, (await fixture.Partition.ReadWithoutRefreshAsync(Key, default))!.Value.GetFirstRow());
		fixture.ReadRecent = null;
		Assert.IsNotNull(await fixture.ReadAsync());
		Assert.AreEqual(failedRead, callbacks);
		Assert.AreEqual(1, fixture.Appends.Count);
	}

	[TestMethod]
	[DataRow(2, false, false)]
	[DataRow(2, false, true)]
	[DataRow(2, true, false)]
	[DataRow(2, true, true)]
	[DataRow(3, false, false)]
	[DataRow(3, false, true)]
	[DataRow(3, true, false)]
	[DataRow(3, true, true)]
	public async Task FailedInsertLeavesNoNewRetentionEvidenceAfterRestartAsync(int engine, bool cancel, bool existing)
	{
		DataStoreRefRecord originalRecord = Record(true);
		originalRecord.Metadata = originalRecord.Metadata with { MutationId = new CbObjectId(1, 0, 0) };
		byte[] original = DataStoreRefRecord.Serialize(originalRecord);
		DataStoreRefRecord incoming = Record(true);
		incoming.Metadata = DataStoreMergeMetadata.CreateMutation(DateTime.UtcNow, isFinalized: true) with { MutationId = new CbObjectId(2, 0, 0) };
		List<(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)> durable = new();
		await using (Fixture fixture = new Fixture(engine))
		{
			fixture.Settings.RefMergeWritesEnabled = true;
			if (existing)
			{
				fixture.Entries.Add((DataStoreSegmentId.NewId(), Key, original));
			}
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			fixture.OnWritten = async (_, _) =>
			{
				await Task.Yield();
				Assert.AreEqual(0, fixture.Appends.Count, "The dependency callback must run before append.");
				if (cancel)
				{
					// A callback can complete normally after cancellation; the caller still must not append.
					await cancellation.CancelAsync();
					return;
				}
				throw new RemoteServiceException("Dependency keepalive failed.");
			};
			if (cancel)
			{
				await Assert.ThrowsExactlyAsync<OperationCanceledException>(() => fixture.Partition.InsertAsync(Key, incoming, true, cancellation.Token));
			}
			else
			{
				await Assert.ThrowsExactlyAsync<RemoteServiceException>(() => fixture.Partition.InsertAsync(Key, incoming, true, cancellation.Token));
			}
			Assert.AreEqual(0, fixture.Appends.Count);
			Assert.IsNull(fixture.Recent);
			DataStorePartitionValue? retained = await fixture.Partition.ReadWithoutRefreshAsync(Key, default);
			Assert.AreEqual(existing, retained.HasValue);
			if (existing)
			{
				CollectionAssert.AreEqual(original, retained!.Value.GetFirstRow());
			}
			durable.AddRange(fixture.Entries);
			durable.AddRange(fixture.Appends.Select(payload => (DataStoreSegmentId.NewId(), Key, payload)));
		}
		await using Fixture restarted = new Fixture(engine);
		restarted.Settings.RefMergeWritesEnabled = true;
		restarted.Entries.AddRange(durable);
		DataStorePartitionValue? recovered = await restarted.Partition.ReadWithoutRefreshAsync(Key, default);
		Assert.AreEqual(existing, recovered.HasValue);
		if (existing)
		{
			CollectionAssert.AreEqual(original, recovered!.Value.GetFirstRow());
		}
		int callbacks = 0;
		restarted.OnWritten = (_, _) =>
		{
			Assert.AreEqual(0, restarted.Appends.Count);
			callbacks++;
			return Task.CompletedTask;
		};
		await restarted.Partition.InsertAsync(Key, incoming, true, default);
		Assert.AreEqual(1, callbacks, "A retried insert must finish its dependency work after restart.");
		Assert.AreEqual(1, restarted.Appends.Count);
		CollectionAssert.AreEqual(DataStoreRefRecord.Serialize(incoming), restarted.Appends[0]);
		await restarted.Partition.InsertAsync(Key, incoming, true, default);
		Assert.AreEqual(1, callbacks);
		Assert.AreEqual(1, restarted.Appends.Count);
	}

	[TestMethod]
	[DataRow(2, false)]
	[DataRow(2, true)]
	[DataRow(3, false)]
	[DataRow(3, true)]
	public async Task FailedRefreshRemainsDueAfterRestartAsync(int engine, bool cancel)
	{
		DataStoreRefRecord original = Record(true);
		DataStoreSegmentId segment = new DataStoreSegmentId(0, 1, 1, 1);
		byte[] payload = DataStoreRefRecord.Serialize(original);
		await using (Fixture fixture = new Fixture(engine))
		{
			fixture.Settings.RefMergeWritesEnabled = true;
			fixture.Entries.Add((segment, Key, payload));
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			fixture.OnWritten = async (_, _) =>
			{
				await Task.Yield();
				if (cancel)
				{
					// Even a callback that returns normally must not append after cancellation.
					await cancellation.CancelAsync();
					return;
				}
				throw new RemoteServiceException("Dependency refresh failed.");
			};
			if (cancel)
			{
				await Assert.ThrowsExactlyAsync<OperationCanceledException>(() => fixture.Partition.EnsureRefreshAsync(Key, cancellation.Token));
			}
			else
			{
				await Assert.ThrowsExactlyAsync<RemoteServiceException>(() => fixture.Partition.EnsureRefreshAsync(Key, cancellation.Token));
			}
			Assert.AreEqual(0, fixture.Appends.Count, "An unfinished dependency refresh must not create new retention evidence.");
			Assert.IsNull(fixture.Recent);
			DataStorePartitionValue? retained = await fixture.Partition.ReadWithoutRefreshAsync(Key, default);
			Assert.IsNotNull(retained);
			CollectionAssert.AreEqual(payload, retained.Value.GetFirstRow());
		}
		await using Fixture restarted = new Fixture(engine);
		restarted.Settings.RefMergeWritesEnabled = true;
		restarted.Entries.Add((segment, Key, payload));
		int callbacks = 0;
		restarted.OnWritten = (_, _) =>
		{
			callbacks++;
			return Task.CompletedTask;
		};
		Assert.IsNotNull(await restarted.ReadAsync());
		Assert.AreEqual(1, callbacks, "Replayed retention evidence must still require the unfinished dependency refresh.");
		Assert.AreEqual(1, restarted.Appends.Count);
		Assert.AreEqual(original.Metadata.MutationId, restarted.LastRecord().Metadata.MutationId);
		await restarted.ReadAsync();
		Assert.AreEqual(1, callbacks);
	}

	[TestMethod]
	[DataRow(2, false, false)]
	[DataRow(2, false, true)]
	[DataRow(2, true, false)]
	[DataRow(2, true, true)]
	[DataRow(3, false, false)]
	[DataRow(3, false, true)]
	[DataRow(3, true, false)]
	[DataRow(3, true, true)]
	public async Task RefreshCannotOverwriteRemoteMutationDuringDependenciesAsync(int engine, bool background, bool deleted)
	{
		await using Fixture fixture = new Fixture(engine, background);
		fixture.Settings.RefMergeWritesEnabled = true;
		fixture.Entries.Add((new DataStoreSegmentId(0, 1, 1, 1), Key, DataStoreRefRecord.Serialize(Record(true))));
		byte[] newer = DataStoreRefRecord.Serialize(deleted ? Tombstone() : Record(true));
		int callbacks = 0;
		fixture.OnWritten = async (_, _) =>
		{
			await Task.Yield();
			callbacks++;
			fixture.Recent = newer;
		};
		if (background)
		{
			Assert.IsNotNull(await fixture.ReadAsync());
			await fixture.Refreshes.StartAsync(default);
			await fixture.Refreshes.DrainAsync(default).WaitAsync(TimeSpan.FromSeconds(10));
		}
		else
		{
			await fixture.Partition.EnsureRefreshAsync(Key, default);
		}
		Assert.AreEqual(1, callbacks);
		Assert.AreEqual(0, fixture.Appends.Count);
		CollectionAssert.AreEqual(newer, fixture.Recent!);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task ReadRefreshCannotOverwriteObservedRedisDeletionAsync(bool background)
	{
		await using Fixture fixture = new(1, background);
		fixture.Entries.Add((new DataStoreSegmentId(0, 1, 1, 1), Key, DataStoreRefRecord.Serialize(Record(true))));
		fixture.Recent = DataStoreRefRecord.Serialize(Tombstone());
		Assert.IsNull(await fixture.ReadAsync(true));
		if (background)
		{
			await fixture.Refreshes.StartAsync(default);
			await fixture.Refreshes.DrainAsync(default).WaitAsync(TimeSpan.FromSeconds(10));
		}
		Assert.AreEqual(0, fixture.Appends.Count);
	}

	[TestMethod]
	public async Task PagedLiveMetadataAndKeyEnumerationDoNotReadPayloadsAsync()
	{
		await using Fixture fixture = new(3);
		DataStoreRefRecord record = Record();
		record.Blob = new byte[10000];
		fixture.Entries.Add((DataStoreSegmentId.NewId(), Key, DataStoreRefRecord.Serialize(record)));
		await fixture.Partition.EnsureHydrationAsync(default);
		int reads = 0;
		fixture.Storage.BeforeRead = () => reads++;
		PartitionReadResult result = await fixture.Partition.FindRecordAsync(Key, false, false, false, default);
		Assert.IsTrue(result.Metadata.HasValue);
		Assert.AreEqual(24, result.Metadata.Value.Header.Length);
		Assert.AreEqual(1, await fixture.Partition.EnumerateKeysAsync(default).CountAsync());
		Assert.AreEqual(0, reads);
		Assert.AreEqual(0L, fixture.Storage.Statistics.ResidentBytes);
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task StaleFinalizationPreservesRefreshedMetadataAsync(int engine)
	{
		await using Fixture fixture = new(engine);
		DataStoreRefRecord stale = Record();
		DataStoreRefRecord refreshed = stale;
		refreshed.Metadata = refreshed.Metadata.Refresh(DateTime.UtcNow);
		fixture.Entries.Add((DataStoreSegmentId.NewId(), Key, DataStoreRefRecord.Serialize(refreshed)));
		await fixture.Partition.InsertAsync(Key, stale, true, default);
		DataStoreRefRecord finalized = fixture.LastRecord();
		Assert.AreEqual(refreshed.Metadata with { IsFinalized = true }, finalized.Metadata);
		Assert.AreEqual(0L, fixture.Storage.Statistics.ResidentBytes);
		int count = fixture.Appends.Count;
		await fixture.Partition.InsertAsync(Key, stale, false, default);
		Assert.AreEqual(count, fixture.Appends.Count, "An identical retry cannot reduce freshness or finalization.");
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task LegacyFinalizationBridgeDoesNotAllocateMutationAsync(bool alreadyFinalized)
	{
		await using Fixture fixture = new(1);
		DataStoreRefRecord legacy = new(BlobId.FromBlob(new byte[] { 1 }), new byte[] { 1 });
		if (alreadyFinalized)
		{
			fixture.Entries.Add((DataStoreSegmentId.NewId(), Key, DataStoreRefRecord.Serialize(legacy)));
		}
		else
		{
			await fixture.Partition.InsertAsync(Key, legacy, false, default);
		}
		DataStorePartitionValue value = (await fixture.ReadAsync())!.Value;
		value.AsObject(out DataStoreRefRecord decoded);
		Assert.AreEqual(alreadyFinalized, decoded.Metadata.IsFinalized);
		CollectionAssert.AreEqual(DataStoreRefRecord.Serialize(legacy), DataStoreRefRecord.Serialize(decoded));
		int count = fixture.Appends.Count;
		fixture.Settings.RefMergeWritesEnabled = true;
		await fixture.References.FinalizeAsync(Ns, Bucket, Ref, BlobId.FromIoHash(legacy.BlobHash));
		DataStorePartitionValue finalized = (await fixture.ReadAsync())!.Value;
		finalized.AsObject(out DataStoreRefRecord record);
		Assert.AreEqual(CbObjectId.Zero, record.Metadata.MutationId);
		Assert.AreEqual(0L, record.Metadata.FreshnessUtcTicks);
		Assert.IsTrue(record.Metadata.IsFinalized);
		Assert.AreEqual(count + (alreadyFinalized ? 0 : 1), fixture.Appends.Count);
	}

	private sealed class TestLog(Fixture fixture) : IDataStoreTableLog, IDataStoreHydrationSource
	{
		public bool ReadRecentValueSupported => true;
		public TableType Type => TableType.Ref;
		public KeyspaceId Keyspace => KeyspaceId.FromNamespace(Ns);
		public string Prefix => Bucket.ToString();
		public Task<byte[]?> ReadRecentValueAsync(DataStorePartitionKey key) => fixture.ReadRecent?.Invoke() ?? Task.FromResult(fixture.Recent);
		public IAsyncEnumerable<(DataStoreSegmentId, DataStorePartitionKey, byte[])> GetEntriesAsync(DataStoreSegmentId? startSegment = null,
			Action<DataStoreSegmentId, Exception>? onSegmentSkipped = null, CancellationToken cancellationToken = default)
		{
			if (fixture.SkipSegment)
			{
				onSegmentSkipped?.Invoke(default, new InvalidDataException("Injected skipped segment."));
			}
			return fixture.Entries.ToArray().ToAsyncEnumerable();
		}
		public Task ReplayPayloadsAsync(DataStorePayloadSink sink, DataStoreSegmentId? startSegment = null,
			Action<DataStoreSegmentId, Exception>? onSegmentSkipped = null, CancellationToken cancellationToken = default)
		{
			if (fixture.SkipSegment)
			{
				onSegmentSkipped?.Invoke(default, new InvalidDataException("Injected skipped segment."));
			}
			foreach ((DataStoreSegmentId segment, DataStorePartitionKey key, byte[] payload) in fixture.Entries)
			{
				sink.Invoke(segment, key, payload);
			}
			return Task.CompletedTask;
		}
		public Task InsertAsync(DataStorePartitionKey key, byte[] data, CancellationToken cancellationToken = default)
		{
			fixture.Appends.Add(data);
			fixture.Recent = data;
			return Task.CompletedTask;
		}
		public Task<int> RunGarbageCollectionAsync(CancellationToken cancellationToken) => Task.FromResult(1);
		public Task FlushAsync() => Task.CompletedTask;
		public Task DownloadLogSegmentAsync(DataStoreSegmentId segmentId, CancellationToken cancellationToken) => Task.CompletedTask;
		public Task ReconcileLogEntriesAsync(bool allowUploads = true, CancellationToken cancellationToken = default) => Task.CompletedTask;
		public Task DropPartitionAsync(CancellationToken cancellationToken) => Task.CompletedTask;
	}

	private sealed class Fixture : IAsyncDisposable
	{
		private readonly ServiceProvider _provider;
		private readonly string _root = Path.Combine(Path.GetTempPath(), "jupiter-ref-storage-" + Guid.NewGuid().ToString("N"));
		public DataStoreSettings Settings { get; }
		public DataStoreTablePartition<DataStoreRefRecord> Partition { get; }
		public DataStoreReferencesStore References { get; }
		public IDataStoreTable<DataStoreRefRecord> Table { get; }
		public BlockPayloadStorage Storage => _provider.GetRequiredService<BlockPayloadStorage>();
		public DataStoreRefreshService Refreshes => _provider.GetRequiredService<DataStoreRefreshService>();
		public List<byte[]> Appends { get; } = new();
		public List<(DataStoreSegmentId Segment, DataStorePartitionKey Key, byte[] Payload)> Entries { get; } = new();
		public bool SkipSegment { get; set; }
		public byte[]? Recent { get; set; }
		public Func<Task<byte[]?>>? ReadRecent { get; set; }
		public Func<DataStoreRefRecord, CancellationToken, Task>? OnWritten { get; set; }

		public Fixture(int engine, bool background = false)
		{
			Settings = new()
			{
				CompactPartitionsEnabled = engine != 0, DehydrationEnabled = true, BackgroundReadRefreshEnabled = background,
				BlockPartitions = new() { Enabled = engine >= 2, PayloadPaging = new() { Enabled = engine == 3, RootDir = Path.Combine(_root, "payloads") } },
			};
			TestLog log = new(this);
			IOptionsMonitor<DataStoreSettings> options = Mock.Of<IOptionsMonitor<DataStoreSettings>>(o => o.CurrentValue == Settings);
			ServiceCollection services = new();
			services.AddLogging();
			services.AddSingleton(options);
			services.Configure<BufferedPayloadOptions>(o => o.FilesystemTempPayloadRoot = Path.Combine(_root, "temp"));
			services.AddSingleton<BlockPayloadStorage>();
			services.AddSingleton<DataStoreRefreshService>();
			services.AddSingleton(TracerProvider.Default.GetTracer("ref-storage-tests"));
			services.AddSingleton(Mock.Of<IDataStoreTableLogService>(l => l.GetLogFor(It.IsAny<KeyspaceId>(), It.IsAny<TableType>(), It.IsAny<string>()) == log));
			_provider = services.BuildServiceProvider();
			Partition = new(_provider, KeyspaceId.FromNamespace(Ns), TableType.Ref, Bucket.ToString(), Settings.CompactPartitionsEnabled,
				(_, _, record, token) => OnWritten?.Invoke(record, token) ?? Task.CompletedTask);
			DataStoreTableService tableService = new(_provider);
			Table = tableService.GetTableByType<DataStoreRefRecord>();
			DataStoreTable<DataStoreRefRecord> table = tableService.GetLocalTableByType<DataStoreRefRecord>();
			ConcurrentDictionary<KeyspaceId, ConcurrentDictionary<string, DataStoreTablePartition<DataStoreRefRecord>>> partitions =
				(ConcurrentDictionary<KeyspaceId, ConcurrentDictionary<string, DataStoreTablePartition<DataStoreRefRecord>>>)typeof(DataStoreTable<DataStoreRefRecord>)
				.GetField("_partitions", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(table)!;
			partitions[KeyspaceId.FromNamespace(Ns)] = new();
			partitions[KeyspaceId.FromNamespace(Ns)][Bucket.ToString()] = Partition;
			References = new(tableService,
				TracerProvider.Default.GetTracer("ref-storage-tests"), Mock.Of<INamespacePolicyResolver>(r => r.GetPoliciesForNs(Ns) == new NamespacePolicy { AllowOverwritesOfRefs = false }), options);
		}

		public Task PutAsync(DataStoreRefRecord record, bool finalized, bool overwrite = false)
			=> References.PutAsync(Ns, Bucket, Ref, BlobId.FromIoHash(record.BlobHash), record.Blob, finalized, overwrite);
		public Task<DataStorePartitionValue?> ReadAsync(bool consistent = false) => Partition.FindAsync(Key, consistent, false, default);
		public DataStoreRefRecord LastRecord()
		{
			DataStoreRefRecord.Deserialize(Appends.Last(), out DataStoreRefRecord record);
			return record;
		}
		public async ValueTask DisposeAsync()
		{
			await Refreshes.StopAsync(default);
			Partition.Dispose();
			await _provider.DisposeAsync();
			if (Directory.Exists(_root))
			{
				Directory.Delete(_root, true);
			}
		}
	}
}
