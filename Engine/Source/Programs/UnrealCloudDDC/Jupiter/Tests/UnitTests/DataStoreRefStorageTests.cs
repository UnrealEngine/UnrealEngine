// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
using Microsoft.Extensions.Logging;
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
					Assert.AreEqual(deleted, await fixture.Partition.EnsureRefreshAsync(Key, default));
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
		int beforeIdentical = fixture.Appends.Count;
		await fixture.PutAsync(original, false);
		DataStoreRefRecord identical = fixture.LastRecord();
		Assert.AreEqual(finalized.Metadata, identical.Metadata);
		Assert.AreEqual(beforeIdentical, fixture.Appends.Count);
		Assert.IsTrue(identical.Metadata.IsFinalized);
		DataStoreRefRecord replacement = new(BlobId.FromBlob(new byte[] { 2 }), new byte[] { 2 });
		int beforeRejected = fixture.Appends.Count;
		await Assert.ThrowsExactlyAsync<RefAlreadyExistsException>(() => fixture.PutAsync(replacement, false));
		Assert.AreEqual(beforeRejected, fixture.Appends.Count);
		await fixture.PutAsync(replacement, false, true);
		Assert.AreNotEqual(identical.Metadata.MutationId, fixture.LastRecord().Metadata.MutationId);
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
		Assert.AreNotEqual(deleted.Metadata.MutationId, fixture.LastRecord().Metadata.MutationId);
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
		fixture.Refreshes.RetryDelay = _ => TimeSpan.Zero;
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

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task IdenticalFinalizedPutsPreserveMetadataAndRepresentationAsync(int engine)
	{
		foreach (bool namespaceOverwrite in new[] { false, true })
		{
			foreach (bool requestOverwrite in new[] { false, true })
			{
				foreach (bool external in new[] { false, true })
				{
					await using Fixture fixture = new Fixture(engine);
					fixture.Settings.RefMergeWritesEnabled = true;
					fixture.Policy.AllowOverwritesOfRefs = namespaceOverwrite;
					DataStoreRefRecord original = Record(true);
					await fixture.PutAsync(external ? original with { Blob = Array.Empty<byte>() } : original, true);
					DataStorePartitionValue before = (await fixture.ReadAsync())!.Value;
					int appends = fixture.Appends.Count;
					foreach (bool finalized in new[] { false, true })
					{
						await fixture.PutAsync(external ? original : original with { Blob = Array.Empty<byte>() }, finalized, requestOverwrite);
						DataStorePartitionValue after = (await fixture.ReadAsync())!.Value;
						Assert.IsTrue(after.IsFinalized);
						Assert.AreEqual(before.LastLogWriteTimeUtc, after.LastLogWriteTimeUtc);
						CollectionAssert.AreEqual(before.GetFirstRow(), after.GetFirstRow());
						Assert.AreEqual(appends, fixture.Appends.Count);
					}
					DataStoreRefRecord different = new DataStoreRefRecord(BlobId.FromBlob(new byte[] { 2 }), new byte[] { 2 });
					if (namespaceOverwrite || requestOverwrite)
					{
						await fixture.PutAsync(different, false, requestOverwrite);
						before.AsObject(out DataStoreRefRecord previous);
						Assert.AreNotEqual(previous.Metadata.MutationId, fixture.LastRecord().Metadata.MutationId);
						Assert.AreEqual(different.BlobHash, fixture.LastRecord().BlobHash);
					}
					else
					{
						await Assert.ThrowsExactlyAsync<RefAlreadyExistsException>(() => fixture.PutAsync(different, false));
						Assert.AreEqual(appends, fixture.Appends.Count);
					}
				}
			}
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
	public async Task IdenticalPutDoesNotReassertContentOverAnUnseenRegionalMutationAsync(int engine, bool aged)
	{
		await using Fixture fixture = new Fixture(engine);
		fixture.Settings.RefMergeWritesEnabled = true;
		DateTime oldUse = new DateTime(2026, 1, 1, 0, 0, 0, DateTimeKind.Utc);
		DataStoreRefRecord original = Record(true) with { Metadata = new DataStoreMergeMetadata(new CbObjectId(1, 0, 0), oldUse.Ticks, false, true) };
		DataStoreRefRecord newer = new DataStoreRefRecord(BlobId.FromBlob(new byte[] { 2 }), new byte[] { 2 })
		{
			Metadata = new DataStoreMergeMetadata(new CbObjectId(2, 0, 0), oldUse.AddDays(1).Ticks, false, true),
		};
		fixture.Entries.Add((aged ? new DataStoreSegmentId(0, 1, 1, 1) : DataStoreSegmentId.NewId(), Key, DataStoreRefRecord.Serialize(original)));
		await fixture.Partition.EnsureHydrationAsync(default);
		DataStorePartitionValue before = (await fixture.Partition.ReadWithoutRefreshAsync(Key, default))!.Value;
		int callbacks = 0;
		fixture.OnWritten = (_, _) =>
		{
			callbacks++;
			return Task.CompletedTask;
		};
		await fixture.PutAsync(original, false);
		DataStorePartitionValue used = (await fixture.Partition.ReadWithoutRefreshAsync(Key, default))!.Value;
		used.AsObject(out DataStoreRefRecord retained);
		Assert.AreEqual(original.Metadata.MutationId, retained.Metadata.MutationId);
		Assert.IsTrue(retained.Metadata.IsFinalized);
		CollectionAssert.AreEqual(original.Blob, retained.Blob);
		Assert.AreEqual(aged ? 1 : 0, callbacks);
		Assert.AreEqual(callbacks, fixture.Appends.Count);
		if (aged)
		{
			Assert.IsTrue(retained.Metadata.FreshnessUtcTicks > newer.Metadata.FreshnessUtcTicks);
			Assert.IsTrue(used.LastLogWriteTimeUtc > before.LastLogWriteTimeUtc);
		}
		else
		{
			Assert.AreEqual(original.Metadata, retained.Metadata);
			Assert.AreEqual(before.LastLogWriteTimeUtc, used.LastLogWriteTimeUtc);
		}
		await fixture.PutAsync(original, true, true);
		Assert.AreEqual(callbacks, fixture.Appends.Count, "Repeated use must not refresh again.");
		Assert.AreEqual(DataStoreMergeOutcome.Updated, await fixture.Partition.MergeAsync(Key, newer, default));
		DataStoreRefRecord winner = fixture.LastRecord();
		Assert.AreEqual(newer.Metadata, winner.Metadata);
		CollectionAssert.AreEqual(newer.Blob, winner.Blob);
		await Assert.ThrowsExactlyAsync<RefAlreadyExistsException>(() => fixture.PutAsync(original, true));
		await fixture.PutAsync(original, true, true);
		Assert.IsTrue(fixture.LastRecord().Metadata.MutationId.CompareTo(newer.Metadata.MutationId) > 0);
		CollectionAssert.AreEqual(original.Blob, fixture.LastRecord().Blob);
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
	public async Task IdenticalPutAwaitsRefreshAndRetriesFailuresAsync(int engine, bool background)
	{
		foreach (bool cancel in new[] { false, true })
		{
			await using Fixture fixture = new Fixture(engine, background);
			fixture.Settings.RefMergeWritesEnabled = true;
			DataStoreRefRecord original = Record(true);
			fixture.Entries.Add((new DataStoreSegmentId(0, 1, 1, 1), Key, DataStoreRefRecord.Serialize(original)));
			await fixture.Partition.EnsureHydrationAsync(default);
			DateTime physicalTime = (await fixture.Partition.ReadWithoutRefreshAsync(Key, default))!.Value.LastLogWriteTimeUtc;
			TaskCompletionSource entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			fixture.OnWritten = async (_, token) =>
			{
				entered.TrySetResult();
				await release.Task.WaitAsync(token);
				throw new IOException("Dependency refresh failed.");
			};
			Task put = fixture.PutAsync(original, false, cancellationToken: cancellation.Token);
			try
			{
				await entered.Task.WaitAsync(TimeSpan.FromSeconds(10));
				Assert.IsFalse(put.IsCompleted, "Accepted use must await dependency keepalive even with background reads enabled.");
				Assert.AreEqual(0, fixture.Appends.Count);
				if (cancel)
				{
					await cancellation.CancelAsync();
					await Assert.ThrowsAsync<OperationCanceledException>(() => put.WaitAsync(TimeSpan.FromSeconds(10)));
				}
				else
				{
					release.SetResult();
					await Assert.ThrowsExactlyAsync<IOException>(() => put.WaitAsync(TimeSpan.FromSeconds(10)));
				}
			}
			finally
			{
				fixture.OnWritten = null;
				release.TrySetResult();
				await cancellation.CancelAsync();
			}
			DataStorePartitionValue failed = (await fixture.Partition.ReadWithoutRefreshAsync(Key, default))!.Value;
			Assert.AreEqual(physicalTime, failed.LastLogWriteTimeUtc);
			CollectionAssert.AreEqual(DataStoreRefRecord.Serialize(original), failed.GetFirstRow());
			Assert.AreEqual(0, fixture.Appends.Count);
			int callbacks = 0;
			fixture.OnWritten = (_, _) =>
			{
				callbacks++;
				return Task.CompletedTask;
			};
			if (background)
			{
				Assert.IsNotNull(await fixture.ReadAsync());
				Assert.AreEqual(1, fixture.Refreshes.PendingCount, "The stale read must queue work before the foreground Put refreshes it.");
				Assert.AreEqual(0, callbacks);
				Assert.AreEqual(0, fixture.Appends.Count);
			}
			await fixture.PutAsync(original, false);
			Assert.AreEqual(original.Metadata.MutationId, fixture.LastRecord().Metadata.MutationId);
			Assert.AreEqual(1, callbacks);
			Assert.AreEqual(1, fixture.Appends.Count);
			await fixture.Refreshes.StartAsync(default);
			await fixture.Refreshes.DrainAsync(default).WaitAsync(TimeSpan.FromSeconds(10));
			Assert.AreEqual(0, fixture.Refreshes.PendingCount);
			await fixture.PutAsync(original, true);
			Assert.AreEqual(1, callbacks, "The queued read refresh must not duplicate a completed foreground refresh.");
			Assert.AreEqual(1, fixture.Appends.Count);
		}
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task IdenticalPutRetainsStagingAndLegacyTransitionsAsync(int engine)
	{
		foreach (bool nativeWrites in new[] { false, true })
		{
			foreach (bool legacy in new[] { false, true })
			{
				foreach (bool finalized in new[] { false, true })
				{
					await using Fixture fixture = new Fixture(engine);
					fixture.Settings.RefMergeWritesEnabled = nativeWrites;
					DataStoreRefRecord original = Record(finalized);
					if (legacy)
					{
						original.Metadata = DataStoreMergeMetadata.FromLegacy(false, finalized);
					}
					fixture.Entries.Add((DataStoreSegmentId.NewId(), Key, DataStoreRefRecord.Serialize(original)));
					await fixture.PutAsync(original, finalized);
					if (nativeWrites && !legacy && finalized)
					{
						Assert.AreEqual(0, fixture.Appends.Count);
					}
					else
					{
						Assert.AreEqual(1, fixture.Appends.Count);
						Assert.AreEqual(!nativeWrites, fixture.LastRecord().Metadata.IsLegacy);
						if (nativeWrites)
						{
							Assert.AreNotEqual(original.Metadata.MutationId, fixture.LastRecord().Metadata.MutationId);
						}
					}
				}
			}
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
	public async Task IdenticalPutCannotRepublishSnapshotAfterRemoteMutationAsync(int engine, bool background)
	{
		foreach (bool deleted in new[] { false, true })
		{
			await using Fixture fixture = new Fixture(engine, background);
			fixture.Settings.RefMergeWritesEnabled = true;
			DataStoreRefRecord original = Record(true);
			fixture.Entries.Add((new DataStoreSegmentId(0, 1, 1, 1), Key, DataStoreRefRecord.Serialize(original)));
			DataStoreRefRecord replacement = deleted ? Tombstone() : new DataStoreRefRecord(BlobId.FromBlob(new byte[] { 2 }), new byte[] { 2 })
			{
				Metadata = DataStoreMergeMetadata.CreateMutation(DateTime.UtcNow, isFinalized: true),
			};
			byte[] newer = DataStoreRefRecord.Serialize(replacement);
			fixture.OnWritten = (_, _) =>
			{
				fixture.Recent = newer;
				return Task.CompletedTask;
			};
			await fixture.PutAsync(original, false);
			Assert.AreEqual(0, fixture.Appends.Count);
			CollectionAssert.AreEqual(newer, fixture.Recent!);
			DataStorePartitionValue? value = await fixture.ReadAsync(consistent: true);
			if (deleted)
			{
				Assert.IsNull(value);
			}
			else
			{
				Assert.IsNotNull(value);
				CollectionAssert.AreEqual(newer, value.Value.GetFirstRow());
			}
		}
	}

	[TestMethod]
	public async Task PutOutcomesDistinguishAcceptedUseFromWritesAndFailuresAsync()
	{
		Dictionary<string, long> outcomes = new Dictionary<string, long>();
		using MeterListener listener = new MeterListener();
		listener.InstrumentPublished = (instrument, meterListener) =>
		{
			if (instrument.Name == "datastore.ref_put.outcomes")
			{
				meterListener.EnableMeasurementEvents(instrument);
			}
		};
		listener.SetMeasurementEventCallback<long>((_, measurement, tags, _) =>
		{
			Assert.AreEqual(1, tags.Length, "Only the bounded outcome is a metric dimension.");
			Assert.AreEqual("outcome", tags[0].Key);
			string outcome = (string)tags[0].Value!;
			outcomes[outcome] = outcomes.GetValueOrDefault(outcome) + measurement;
		});
		listener.Start();
		await using Fixture fixture = new Fixture(3);
		fixture.Settings.RefMergeWritesEnabled = true;
		DataStoreRefRecord original = Record(true);
		await fixture.PutAsync(original, true);
		await fixture.PutAsync(original, false);
		await Assert.ThrowsExactlyAsync<RefAlreadyExistsException>(() => fixture.PutAsync(new DataStoreRefRecord(BlobId.FromBlob(new byte[] { 2 }), new byte[] { 2 }), true));
		using CancellationTokenSource cancellation = new CancellationTokenSource();
		await cancellation.CancelAsync();
		await Assert.ThrowsAsync<OperationCanceledException>(() => fixture.PutAsync(original, true, cancellationToken: cancellation.Token));
		Assert.AreEqual(1L, outcomes["put"]);
		Assert.AreEqual(1L, outcomes["equal_content"]);
		Assert.AreEqual(1L, outcomes["conflict"]);
		Assert.AreEqual(1L, outcomes["canceled"]);
		await using Fixture agedFixture = new Fixture(3, background: true);
		agedFixture.Settings.RefMergeWritesEnabled = true;
		agedFixture.Entries.Add((new DataStoreSegmentId(0, 1, 1, 1), Key, DataStoreRefRecord.Serialize(original)));
		agedFixture.OnWritten = (_, _) => Task.FromException(new IOException("Dependency refresh failed."));
		try
		{
			await Assert.ThrowsExactlyAsync<IOException>(() => agedFixture.PutAsync(original, true));
			Assert.AreEqual(1L, outcomes["error"]);
			Assert.AreEqual(5, outcomes.Count);
		}
		finally
		{
			agedFixture.OnWritten = null;
		}
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task NativePutCannotTreatIncompleteStateAsAnInsertionAsync(int engine)
	{
		foreach (bool deleted in new[] { false, true })
		{
			await using Fixture fixture = new Fixture(engine);
			fixture.Settings.RefMergeWritesEnabled = true;
			fixture.SkipSegment = true;
			if (deleted)
			{
				fixture.Entries.Add((DataStoreSegmentId.NewId(), Key, DataStoreRefRecord.Serialize(Tombstone())));
			}
			await Assert.ThrowsExactlyAsync<PartitionStateIncompleteException>(() => fixture.PutAsync(Record(true), true));
			Assert.AreEqual(0, fixture.Appends.Count);
		}
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task NativeWriteAdmissionDoesNotRefreshTheValueBeingReplacedAsync(int engine)
	{
		foreach (bool background in new[] { false, true })
		{
			await using Fixture fixture = new Fixture(engine, background);
			fixture.Settings.RefMergeWritesEnabled = true;
			DataStoreRefRecord original = Record(true) with { Blob = Array.Empty<byte>() };
			fixture.Entries.Add((new DataStoreSegmentId(0, 1, 1, 1), Key, DataStoreRefRecord.Serialize(original)));
			DataStoreRefRecord replacement = new DataStoreRefRecord(BlobId.FromBlob(new byte[] { 2 }), new byte[] { 2 });
			int oldCallbacks = 0;
			fixture.OnWritten = (record, _) =>
			{
				if (record.BlobHash == original.BlobHash)
				{
					oldCallbacks++;
					throw new IOException("The old dependency is unavailable.");
				}
				return Task.CompletedTask;
			};
			try
			{
				await Assert.ThrowsExactlyAsync<RefAlreadyExistsException>(() => fixture.PutAsync(replacement, true));
				await fixture.PutAsync(replacement, true, overwrite: true);
				Assert.AreEqual(0, oldCallbacks);
				Assert.AreEqual(replacement.BlobHash, fixture.LastRecord().BlobHash);
				Assert.AreNotEqual(original.Metadata.MutationId, fixture.LastRecord().Metadata.MutationId);
				await fixture.Refreshes.StartAsync(default);
				await fixture.Refreshes.DrainAsync(default).WaitAsync(TimeSpan.FromSeconds(10));
				Assert.AreEqual(0, oldCallbacks, "Admission must not queue retention for the old value either.");
			}
			finally
			{
				fixture.OnWritten = null;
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
	public async Task IdenticalPutRecreatesRefRemovedByRebuildAsync(int engine, bool isFinalized)
	{
		await using Fixture fixture = new Fixture(engine);
		fixture.Settings.RefMergeWritesEnabled = true;
		DataStoreRefRecord original = Record(true);
		fixture.Entries.Add((new DataStoreSegmentId(0, 1, 1, 1), Key, DataStoreRefRecord.Serialize(original)));
		Assert.IsNotNull(await fixture.Partition.ReadWithoutRefreshAsync(Key, default));
		TaskCompletionSource<byte[]?> recent = new TaskCompletionSource<byte[]?>(TaskCreationOptions.RunContinuationsAsynchronously);
		fixture.ReadRecent = () => recent.Task;
		Task put = fixture.PutAsync(original, isFinalized);
		Assert.IsFalse(put.IsCompleted);
		try
		{
			fixture.Entries.Clear();
			await fixture.Partition.RunGarbageCollectionAsync(default);
			Assert.IsTrue(await fixture.Partition.RebuildIfPendingAsync(default));
			Assert.IsTrue(fixture.Partition.IsEmpty);
		}
		finally
		{
			fixture.ReadRecent = null;
			recent.TrySetResult(null);
			await put.WaitAsync(TimeSpan.FromSeconds(10));
		}
		Assert.AreEqual(1, fixture.Appends.Count, "A successful Put must insert when its reuse candidate has disappeared.");
		Assert.AreEqual(original.BlobHash, fixture.LastRecord().BlobHash);
		CollectionAssert.AreEqual(original.Blob, fixture.LastRecord().Blob);
		Assert.AreEqual(isFinalized, fixture.LastRecord().Metadata.IsFinalized);
		Assert.AreNotEqual(original.Metadata.MutationId, fixture.LastRecord().Metadata.MutationId);
		Assert.IsNotNull(await fixture.ReadAsync());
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
	public async Task IdenticalPutPreservesRecentMutationAfterRebuildAsync(int engine, bool deleted)
	{
		await using Fixture fixture = new Fixture(engine);
		fixture.Settings.RefMergeWritesEnabled = true;
		DataStoreRefRecord original = Record(true);
		fixture.Entries.Add((new DataStoreSegmentId(0, 1, 1, 1), Key, DataStoreRefRecord.Serialize(original)));
		Assert.IsNotNull(await fixture.Partition.ReadWithoutRefreshAsync(Key, default));
		TaskCompletionSource<byte[]?> recent = new TaskCompletionSource<byte[]?>(TaskCreationOptions.RunContinuationsAsynchronously);
		fixture.ReadRecent = () => recent.Task;
		Task put = fixture.PutAsync(original, finalized: true);
		Assert.IsFalse(put.IsCompleted);
		DataStoreRefRecord replacement = deleted ? Tombstone() : new DataStoreRefRecord(BlobId.FromBlob(new byte[] { 2 }), new byte[] { 2 })
		{
			Metadata = DataStoreMergeMetadata.CreateMutation(DateTime.UtcNow, isFinalized: true),
		};
		byte[] newer = DataStoreRefRecord.Serialize(replacement);
		try
		{
			fixture.Recent = newer;
			fixture.Entries.Clear();
			await fixture.Partition.RunGarbageCollectionAsync(default);
			Assert.IsTrue(await fixture.Partition.RebuildIfPendingAsync(default));
			Assert.IsTrue(fixture.Partition.IsEmpty);
		}
		finally
		{
			fixture.ReadRecent = null;
			recent.TrySetResult(null);
			await put.WaitAsync(TimeSpan.FromSeconds(10));
		}
		Assert.AreEqual(0, fixture.Appends.Count, "A missing resident record must not hide a concurrent remote mutation.");
		CollectionAssert.AreEqual(newer, fixture.Recent!);
		DataStorePartitionValue? retained = await fixture.ReadAsync(consistent: true);
		if (deleted)
		{
			Assert.IsNull(retained);
		}
		else
		{
			Assert.IsNotNull(retained);
			CollectionAssert.AreEqual(newer, retained.Value.GetFirstRow());
		}
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task ReplayKeepsNewerMutationFromEarlierSegmentAsync(int engine)
	{
		await using Fixture fixture = new(engine);
		DataStoreRefRecord newer = ReplayRecord(2, 2, true);
		DataStoreRefRecord older = ReplayRecord(1, 1, true);
		DataStoreSegmentId first = new(0, 1, 1, 1);
		DataStoreSegmentId second = new(0, 2, 1, 1);
		fixture.Entries.Add((first, Key, DataStoreRefRecord.Serialize(newer)));
		fixture.Entries.Add((second, Key, DataStoreRefRecord.Serialize(older)));
		await fixture.Partition.EnsureHydrationAsync(default);
		await AssertReplayAsync(fixture, newer, first.AsTimeOffset().UtcDateTime);
		await fixture.Partition.IncrementallyHydrateAsync(second, default);
		await AssertReplayAsync(fixture, newer, first.AsTimeOffset().UtcDateTime);
		await fixture.Partition.RunGarbageCollectionAsync(default);
		Assert.IsTrue(await fixture.Partition.RebuildIfPendingAsync(default));
		await AssertReplayAsync(fixture, newer, first.AsTimeOffset().UtcDateTime);
		Assert.IsTrue(await fixture.Partition.TryDehydrateIfIdleAsync(TimeSpan.Zero, default));
		await AssertReplayAsync(fixture, newer, first.AsTimeOffset().UtcDateTime);
		Assert.AreEqual(0, fixture.Appends.Count);
	}

	[TestMethod]
	[DataRow(0, false)]
	[DataRow(1, false)]
	[DataRow(1, true)]
	[DataRow(2, false)]
	[DataRow(2, true)]
	[DataRow(3, true)]
	public async Task ReplayMatchesOrderedNativeReducerAsync(int engine, bool disk)
	{
		DataStoreRefRecord staged = ReplayRecord(3, 3);
		DataStoreRefRecord finalized = ReplayRecord(1, 1, true);
		DataStoreRefRecord deleted = ReplayRecord(2, 0, deleted: true);
		DataStoreRefRecord refreshed = staged with { Metadata = staged.Metadata with { FreshnessUtcTicks = staged.Metadata.FreshnessUtcTicks + TimeSpan.TicksPerDay } };
		DataStoreRefRecord finalizedSame = staged with { Metadata = staged.Metadata with { IsFinalized = true } };
		DataStoreRefRecord olderSame = ReplayRecord(1, 3) with { Metadata = finalized.Metadata with { IsFinalized = false, FreshnessUtcTicks = refreshed.Metadata.FreshnessUtcTicks } };
		DataStoreRefRecord[][] histories =
		{
			new[] { staged, olderSame }, new[] { olderSame, staged },
			new[] { staged, refreshed }, new[] { refreshed, staged },
			new[] { staged, finalizedSame }, new[] { finalizedSame, staged },
			new[] { staged, finalized }, new[] { finalized, staged },
			new[] { finalized, deleted }, new[] { deleted, finalized },
			new[] { finalized, deleted, staged }, new[] { deleted, staged, finalized },
			new[] { staged, deleted }, new[] { deleted, staged },
		};
		foreach (bool nativeWrites in new[] { false, true })
		{
			foreach (DataStoreRefRecord[] history in histories)
			{
				await using Fixture fixture = new(engine);
				fixture.Settings.RefMergeWritesEnabled = nativeWrites;
				fixture.Settings.DiskBackedRebuild.Enabled = disk;
				DataStoreRefRecord? expected = null;
				foreach (DataStoreRefRecord record in history)
				{
					expected = DataStoreRefRecord.Merge(expected, record).Record;
					fixture.Entries.Add((new DataStoreSegmentId(0, 1, 1, 1), Key, DataStoreRefRecord.Serialize(record)));
				}
				await AssertReplayAsync(fixture, expected!.Value, fixture.Entries[0].Segment.AsTimeOffset().UtcDateTime);
				await fixture.Partition.RunGarbageCollectionAsync(default);
				Assert.IsTrue(await fixture.Partition.RebuildIfPendingAsync(default));
				await AssertReplayAsync(fixture, expected.Value, fixture.Entries[0].Segment.AsTimeOffset().UtcDateTime);
				Assert.AreEqual(expected.Value.Metadata.IsDeleted ? 0 : 1, await fixture.Partition.EnumerateKeysAsync(default).CountAsync());
				Assert.AreEqual(0, fixture.Appends.Count);
			}
		}
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task NativeOverwriteDoesNotInheritReplayedLegacyFinalizationAsync(int engine)
	{
		await using Fixture fixture = new(engine);
		DataStoreRefRecord legacy = new(BlobId.FromBlob(new byte[] { 1 }), new byte[] { 1 });
		DataStoreRefRecord native = ReplayRecord(1, 2);
		await fixture.Partition.InsertAsync(Key, legacy, false, default);
		await fixture.Partition.InsertAsync(Key, native, false, default);
		Assert.IsFalse((await fixture.Partition.ReadWithoutRefreshAsync(Key, default))!.Value.IsFinalized);
		foreach (byte[] payload in fixture.Appends)
		{
			fixture.Entries.Add((new DataStoreSegmentId(0, 1, 1, 1), Key, payload));
		}
		fixture.Recent = null;
		Assert.IsTrue(await fixture.Partition.TryDehydrateIfIdleAsync(TimeSpan.Zero, default));
		await AssertReplayAsync(fixture, native, fixture.Entries[^1].Segment.AsTimeOffset().UtcDateTime);
		await fixture.Partition.RunGarbageCollectionAsync(default);
		Assert.IsTrue(await fixture.Partition.RebuildIfPendingAsync(default));
		await AssertReplayAsync(fixture, native, fixture.Entries[^1].Segment.AsTimeOffset().UtcDateTime);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task MixedLegacyIncrementalReplayDoesNotReadResidentBodyAsync(bool nativeFirst)
	{
		await using Fixture fixture = new(3);
		DataStoreRefRecord legacy = new(BlobId.FromBlob(new byte[] { 1 }), new byte[] { 1 });
		DataStoreRefRecord native = ReplayRecord(1, 2);
		DataStoreSegmentId first = new(0, 1, 1, 1);
		DataStoreSegmentId second = new(0, 2, 1, 1);
		fixture.Entries.Add((first, Key, DataStoreRefRecord.Serialize(nativeFirst ? native : legacy)));
		await fixture.Partition.EnsureHydrationAsync(default);
		fixture.Entries.Clear();
		fixture.Entries.Add((second, Key, DataStoreRefRecord.Serialize(nativeFirst ? legacy : native)));
		int reads = 0;
		fixture.Storage.BeforeRead = () => reads++;
		await fixture.Partition.IncrementallyHydrateAsync(second, default);
		Assert.AreEqual(0, reads, "A mixed legacy/native transition needs no resident merge metadata or body.");
		CollectionAssert.AreEqual(fixture.Entries[0].Payload, (await fixture.Partition.ReadWithoutRefreshAsync(Key, default))!.Value.GetFirstRow());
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
	public async Task WriterRollbackSurvivesReplayAsync(int engine, bool deleted)
	{
		foreach (bool disk in new[] { false, true })
		{
			await using Fixture fixture = new(engine);
			fixture.Settings.DiskBackedRebuild.Enabled = disk;
			fixture.Settings.RefMergeWritesEnabled = true;
			await fixture.PutAsync(ReplayRecord(1, 1), false);
			if (deleted)
			{
				await fixture.References.DeleteAsync(Ns, Bucket, Ref);
			}
			fixture.Settings.RefMergeWritesEnabled = false;
			DataStoreRefRecord replacement = new(BlobId.FromBlob(new byte[] { 2 }), new byte[] { 2 });
			await fixture.PutAsync(replacement, false, overwrite: true);
			byte[] expected = DataStoreRefRecord.Serialize(replacement);
			CollectionAssert.AreEqual(expected, (await fixture.Partition.ReadWithoutRefreshAsync(Key, default))!.Value.GetFirstRow());
			int appends = fixture.Appends.Count;
			for (int index = 0; index < appends; index++)
			{
				fixture.Entries.Add((new DataStoreSegmentId(0, (uint)index + 1, 1, 1), Key, fixture.Appends[index]));
			}
			fixture.Recent = null;
			Assert.IsTrue(await fixture.Partition.TryDehydrateIfIdleAsync(TimeSpan.Zero, default));
			CollectionAssert.AreEqual(expected, (await fixture.Partition.ReadWithoutRefreshAsync(Key, default))!.Value.GetFirstRow());
			await fixture.Partition.RunGarbageCollectionAsync(default);
			Assert.IsTrue(await fixture.Partition.RebuildIfPendingAsync(default));
			CollectionAssert.AreEqual(expected, (await fixture.Partition.ReadWithoutRefreshAsync(Key, default))!.Value.GetFirstRow());
			Assert.AreEqual(appends, fixture.Appends.Count);
		}
	}

	[TestMethod]
	[DataRow(0, false)]
	[DataRow(1, false)]
	[DataRow(1, true)]
	[DataRow(2, false)]
	[DataRow(2, true)]
	[DataRow(3, true)]
	public async Task MixedLegacyReplayKeepsEncounterOrderAsync(int engine, bool disk)
	{
		DataStoreRefRecord native = ReplayRecord(2, 2);
		DataStoreRefRecord legacy = new(BlobId.FromBlob(new byte[] { 1 }), new byte[] { 1 });
		DataStoreRefRecord[][] histories =
		{
			new[] { native, legacy }, new[] { legacy, native },
			new[] { ReplayRecord(2, 0, deleted: true), legacy },
			new[] { native, ReplayRecord(0, 1, true) }, new[] { ReplayRecord(0, 1, true), native },
			new[] { native, legacy, ReplayRecord(1, 3) },
		};
		foreach (DataStoreRefRecord[] history in histories)
		{
			await using Fixture fixture = new(engine);
			fixture.Settings.DiskBackedRebuild.Enabled = disk;
			for (int index = 0; index < history.Length; index++)
			{
				fixture.Entries.Add((new DataStoreSegmentId(0, (uint)index + 1, 1, 1), Key, DataStoreRefRecord.Serialize(history[index])));
			}
			await CheckAsync();
			await fixture.Partition.RunGarbageCollectionAsync(default);
			Assert.IsTrue(await fixture.Partition.RebuildIfPendingAsync(default));
			await CheckAsync();
			Assert.AreEqual(0, fixture.Appends.Count);

			async Task CheckAsync()
			{
				DataStorePartitionValue? value = await fixture.Partition.ReadWithoutRefreshAsync(Key, default);
				Assert.IsNotNull(value);
				CollectionAssert.AreEqual(DataStoreRefRecord.Serialize(history[^1]), value.Value.GetFirstRow());
				Assert.AreEqual(fixture.Entries[^1].Segment.AsTimeOffset().UtcDateTime, value.Value.LastLogWriteTimeUtc);
				if (!history[^1].Metadata.IsLegacy)
				{
					Assert.IsFalse(value.Value.IsFinalized, "Assumed legacy finalization must not finalize a native successor.");
				}
			}
		}
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task MixedLegacyIncrementalReplayKeepsEncounterOrderAsync(int engine)
	{
		foreach (bool versionedLegacy in new[] { false, true })
		{
			await using Fixture fixture = new(engine);
			DataStoreRefRecord legacy = versionedLegacy ? ReplayRecord(0, 1, true) : new(BlobId.FromBlob(new byte[] { 1 }), new byte[] { 1 });
			DataStoreRefRecord[] history = { ReplayRecord(3, 3), legacy, ReplayRecord(2, 2), ReplayRecord(4, 0, deleted: true), legacy };
			await fixture.Partition.EnsureHydrationAsync(default);
			foreach (DataStoreRefRecord record in history)
			{
				fixture.Entries.Clear();
				DataStoreSegmentId segment = new(0, 1, 1, 1);
				fixture.Entries.Add((segment, Key, DataStoreRefRecord.Serialize(record)));
				await fixture.Partition.IncrementallyHydrateAsync(segment, default);
				DataStorePartitionValue value = (await fixture.Partition.ReadWithoutRefreshAsync(Key, default))!.Value;
				CollectionAssert.AreEqual(DataStoreRefRecord.Serialize(record), value.GetFirstRow());
				if (!record.Metadata.IsLegacy)
				{
					Assert.IsFalse(value.IsFinalized);
				}
				if (record.Metadata.IsDeleted)
				{
					Assert.IsNull(await fixture.ReadAsync());
				}
			}
			Assert.AreEqual(0, fixture.Appends.Count);
		}
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task IncrementalReplayFoldsOnlyNewInputsAsync(int engine)
	{
		DataStoreRefRecord finalized = ReplayRecord(1, 1, true);
		DataStoreRefRecord deleted = ReplayRecord(2, 0, deleted: true);
		DataStoreRefRecord recreated = ReplayRecord(3, 3);
		foreach (DataStoreRefRecord[] history in new[] { new[] { finalized, deleted, recreated }, new[] { deleted, recreated, finalized } })
		{
			await using Fixture fixture = new(engine);
			await fixture.Partition.EnsureHydrationAsync(default);
			DataStoreRefRecord? expected = null;
			foreach (DataStoreRefRecord record in history)
			{
				expected = DataStoreRefRecord.Merge(expected, record).Record;
				fixture.Entries.Clear();
				DataStoreSegmentId segment = new(0, 1, 1, 1);
				fixture.Entries.Add((segment, Key, DataStoreRefRecord.Serialize(record)));
				await fixture.Partition.IncrementallyHydrateAsync(segment, default);
				await AssertReplayAsync(fixture, expected.Value, segment.AsTimeOffset().UtcDateTime);
			}
			Assert.AreEqual(0, fixture.Appends.Count);
		}
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task LegacyReplayAndPhysicalDeletesKeepEncounterOrderAsync(int engine)
	{
		DataStoreRefRecord first = new(BlobId.FromBlob(new byte[] { 1 }), new byte[] { 1 });
		DataStoreRefRecord second = new(BlobId.FromBlob(new byte[] { 2 }), new byte[] { 2 });
		DataStoreRefRecord native = ReplayRecord(2, 3);
		byte[][][] histories =
		{
			new[] { DataStoreRefRecord.Serialize(first), DataStoreRefRecord.Serialize(second) },
			new[] { DataStoreRefRecord.Serialize(native), Array.Empty<byte>(), DataStoreRefRecord.Serialize(second) },
			new[] { DataStoreRefRecord.Serialize(native), Array.Empty<byte>(), DataStoreRefRecord.Serialize(ReplayRecord(1, 2)) },
			new[] { DataStoreRefRecord.Serialize(ReplayRecord(0, 1)), DataStoreRefRecord.Serialize(ReplayRecord(0, 2)) },
		};
		foreach (byte[][] history in histories)
		{
			await using Fixture fixture = new(engine);
			DataStoreSegmentId segment = new(0, 1, 1, 1);
			foreach (byte[] payload in history)
			{
				fixture.Entries.Add((segment, Key, payload));
			}
			await fixture.Partition.EnsureHydrationAsync(default);
			CollectionAssert.AreEqual(history[^1], (await fixture.Partition.ReadWithoutRefreshAsync(Key, default))!.Value.GetFirstRow());
			await fixture.Partition.RunGarbageCollectionAsync(default);
			Assert.IsTrue(await fixture.Partition.RebuildIfPendingAsync(default));
			CollectionAssert.AreEqual(history[^1], (await fixture.Partition.ReadWithoutRefreshAsync(Key, default))!.Value.GetFirstRow());
			fixture.Entries.Clear();
			fixture.Entries.Add((segment, Key, Array.Empty<byte>()));
			await fixture.Partition.IncrementallyHydrateAsync(segment, default);
			Assert.IsTrue(fixture.Partition.IsEmpty);
			Assert.AreEqual(0, fixture.Appends.Count);
		}
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task ReplayPhysicalAgeRequiresCompleteDurableEvidenceAsync(int engine)
	{
		DataStoreRefRecord staged = ReplayRecord(3, 3);
		DataStoreRefRecord finalizedOlder = staged with { Metadata = staged.Metadata with { FreshnessUtcTicks = staged.Metadata.FreshnessUtcTicks - 1, IsFinalized = true } };
		DataStoreRefRecord combined = DataStoreRefRecord.Merge(staged, finalizedOlder).Record;
		DataStoreSegmentId oldSegment = new(0, 1, 1, 1);
		DataStoreSegmentId recentSegment = new(0, 2, 1, 1);
		await using Fixture fixture = new(engine);
		fixture.Entries.Add((oldSegment, Key, DataStoreRefRecord.Serialize(staged)));
		fixture.Entries.Add((recentSegment, Key, DataStoreRefRecord.Serialize(finalizedOlder)));
		await AssertReplayAsync(fixture, combined, oldSegment.AsTimeOffset().UtcDateTime);
		await fixture.Partition.RunGarbageCollectionAsync(default);
		Assert.IsTrue(await fixture.Partition.RebuildIfPendingAsync(default));
		await AssertReplayAsync(fixture, combined, oldSegment.AsTimeOffset().UtcDateTime);
		fixture.Entries.Clear();
		fixture.Entries.Add((recentSegment, Key, DataStoreRefRecord.Serialize(combined)));
		await fixture.Partition.IncrementallyHydrateAsync(recentSegment, default);
		await AssertReplayAsync(fixture, combined, recentSegment.AsTimeOffset().UtcDateTime);
		Assert.AreEqual(0, fixture.Appends.Count);
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task ReplayConflictCannotPublishReplacementAsync(int engine)
	{
		await using Fixture fixture = new(engine);
		DataStoreRefRecord first = ReplayRecord(1, 1);
		DataStoreRefRecord conflicting = ReplayRecord(1, 2);
		DataStoreSegmentId segment = new(0, 1, 1, 1);
		fixture.Entries.Add((segment, Key, DataStoreRefRecord.Serialize(first)));
		fixture.Entries.Add((segment, Key, DataStoreRefRecord.Serialize(conflicting)));
		await Assert.ThrowsExactlyAsync<InvalidDataException>(() => fixture.Partition.EnsureHydrationAsync(default));
		Assert.IsTrue(fixture.Partition.IsEmpty);
		Assert.IsFalse(fixture.Partition.IsHydrated);
		fixture.Entries.RemoveAt(1);
		await fixture.Partition.EnsureHydrationAsync(default);
		fixture.Entries.Add((segment, Key, DataStoreRefRecord.Serialize(conflicting)));
		await fixture.Partition.RunGarbageCollectionAsync(default);
		fixture.Logger.Invocations.Clear();
		await Assert.ThrowsExactlyAsync<InvalidDataException>(() => fixture.Partition.RebuildIfPendingAsync(default));
		string rebuildMessage = fixture.Logger.Invocations.Last(invocation => invocation.Method.Name == "Log" && (LogLevel)invocation.Arguments[0] == LogLevel.Error).Arguments[2].ToString()!;
		StringAssert.Contains(rebuildMessage, Key.ToString(), StringComparison.Ordinal);
		StringAssert.Contains(rebuildMessage, segment.ToString(), StringComparison.Ordinal);
		StringAssert.Contains(rebuildMessage, "rebuilding", StringComparison.Ordinal);
		await AssertReplayAsync(fixture, first, segment.AsTimeOffset().UtcDateTime);
		Assert.IsNotNull(fixture.Partition.GetPendingRebuild());
		await Assert.ThrowsExactlyAsync<InvalidDataException>(() => fixture.Partition.IncrementallyHydrateAsync(segment, default));
		Assert.IsTrue(fixture.Partition.IsDegraded);
		string message = fixture.Logger.Invocations.Last(invocation => invocation.Method.Name == "Log" && (LogLevel)invocation.Arguments[0] == LogLevel.Error).Arguments[2].ToString()!;
		StringAssert.Contains(message, Key.ToString(), StringComparison.Ordinal);
		StringAssert.Contains(message, segment.ToString(), StringComparison.Ordinal);
		Assert.AreEqual(0, fixture.Appends.Count);
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task DirtyOlderNativeWriteCannotOverwriteNewerShadowAsync(int engine)
	{
		await using Fixture fixture = new(engine);
		DataStoreRefRecord original = ReplayRecord(1, 1);
		DataStoreRefRecord local = ReplayRecord(2, 2);
		DataStoreRefRecord remote = ReplayRecord(3, 3);
		DataStoreSegmentId segment = new(0, 1, 1, 1);
		fixture.Entries.Add((segment, Key, DataStoreRefRecord.Serialize(original)));
		await fixture.Partition.EnsureHydrationAsync(default);
		fixture.Entries.Add((segment, Key, DataStoreRefRecord.Serialize(remote)));
		await fixture.Partition.RunGarbageCollectionAsync(default);
		DataStoreRebuildTestHooks.BeforeSwapAsync = () => fixture.Partition.InsertAsync(Key, local, false, default);
		try
		{
			Assert.IsTrue(await fixture.Partition.RebuildIfPendingAsync(default));
		}
		finally
		{
			DataStoreRebuildTestHooks.BeforeSwapAsync = null;
		}
		fixture.Recent = null;
		await AssertReplayAsync(fixture, remote, segment.AsTimeOffset().UtcDateTime);
		Assert.AreEqual(1, fixture.Appends.Count);
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task RebuildWaitsForNativeWriteBeforeReconcilingAsync(int engine)
	{
		await using Fixture fixture = new(engine);
		DataStoreRefRecord original = ReplayRecord(1, 1);
		DataStoreRefRecord local = ReplayRecord(2, 2);
		DataStoreRefRecord remote = ReplayRecord(3, 3);
		DataStoreSegmentId segment = new(0, 1, 1, 1);
		fixture.Entries.Add((segment, Key, DataStoreRefRecord.Serialize(original)));
		await fixture.Partition.EnsureHydrationAsync(default);
		fixture.Entries.Add((segment, Key, DataStoreRefRecord.Serialize(remote)));
		await fixture.Partition.RunGarbageCollectionAsync(default);
		TaskCompletionSource entered = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		Task write = Task.CompletedTask;
		fixture.BeforeInsert = () =>
		{
			entered.TrySetResult();
			return release.Task;
		};
		DataStoreRebuildTestHooks.BeforeSwapAsync = async () =>
		{
			write = fixture.Partition.InsertAsync(Key, local, false, default);
			await entered.Task;
		};
		Task<bool> rebuild = fixture.Partition.RebuildIfPendingAsync(default);
		try
		{
			await entered.Task.WaitAsync(TimeSpan.FromSeconds(10));
			await Task.WhenAny(rebuild, Task.Delay(100));
			Assert.IsFalse(rebuild.IsCompleted, "Publication must wait for the write that already read the old resident.");
		}
		finally
		{
			release.TrySetResult();
			await write.WaitAsync(TimeSpan.FromSeconds(10));
			await rebuild.WaitAsync(TimeSpan.FromSeconds(10));
			DataStoreRebuildTestHooks.BeforeSwapAsync = null;
		}
		fixture.Recent = null;
		await AssertReplayAsync(fixture, remote, segment.AsTimeOffset().UtcDateTime);
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task DirtyLegacyWriteRemainsAuthoritativeAsync(int engine)
	{
		await using Fixture fixture = new(engine);
		DataStoreRefRecord remote = ReplayRecord(3, 3);
		DataStoreRefRecord local = new(BlobId.FromBlob(new byte[] { 2 }), new byte[] { 2 });
		DataStoreSegmentId segment = new(0, 1, 1, 1);
		fixture.Entries.Add((segment, Key, DataStoreRefRecord.Serialize(ReplayRecord(1, 1))));
		await fixture.Partition.EnsureHydrationAsync(default);
		fixture.Entries.Add((segment, Key, DataStoreRefRecord.Serialize(remote)));
		await fixture.Partition.RunGarbageCollectionAsync(default);
		DataStoreRebuildTestHooks.BeforeSwapAsync = () => fixture.Partition.InsertAsync(Key, local, true, default);
		try
		{
			Assert.IsTrue(await fixture.Partition.RebuildIfPendingAsync(default));
		}
		finally
		{
			DataStoreRebuildTestHooks.BeforeSwapAsync = null;
		}
		fixture.Recent = null;
		CollectionAssert.AreEqual(DataStoreRefRecord.Serialize(local), (await fixture.Partition.ReadWithoutRefreshAsync(Key, default))!.Value.GetFirstRow());
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task InclusiveReplayPreservesRecreationFinalizationAsync(int engine)
	{
		await using Fixture fixture = new(engine);
		DataStoreSegmentId segment = new(0, 1, 1, 1);
		DataStoreRefRecord recreated = ReplayRecord(3, 3);
		foreach (DataStoreRefRecord record in new[] { ReplayRecord(1, 1, true), ReplayRecord(2, 0, deleted: true), recreated })
		{
			fixture.Entries.Add((segment, Key, DataStoreRefRecord.Serialize(record)));
		}
		await AssertReplayAsync(fixture, recreated, segment.AsTimeOffset().UtcDateTime);
		await fixture.Partition.IncrementallyHydrateAsync(segment, default);
		Assert.IsFalse((await fixture.Partition.ReadWithoutRefreshAsync(Key, default))!.Value.IsFinalized,
			"Replaying the same segment must not finalize an unfinalized recreation.");
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task DirtyRefreshPreservesRecreationFinalizationAsync(int engine)
	{
		await using Fixture fixture = new(engine);
		DataStoreSegmentId segment = new(0, 1, 1, 1);
		DataStoreRefRecord original = ReplayRecord(1, 1, true);
		DataStoreRefRecord recreated = ReplayRecord(3, 3);
		fixture.Entries.Add((segment, Key, DataStoreRefRecord.Serialize(original)));
		await fixture.Partition.EnsureHydrationAsync(default);
		fixture.Entries.Add((segment, Key, DataStoreRefRecord.Serialize(ReplayRecord(2, 0, deleted: true))));
		fixture.Entries.Add((segment, Key, DataStoreRefRecord.Serialize(recreated)));
		await fixture.Partition.RunGarbageCollectionAsync(default);
		DataStoreRefRecord refreshed = original with
		{
			Metadata = original.Metadata with { FreshnessUtcTicks = original.Metadata.FreshnessUtcTicks + TimeSpan.TicksPerDay },
		};
		DataStoreRebuildTestHooks.BeforeSwapAsync = () => fixture.Partition.InsertAsync(Key, refreshed, true, default);
		try
		{
			Assert.IsTrue(await fixture.Partition.RebuildIfPendingAsync(default));
		}
		finally
		{
			DataStoreRebuildTestHooks.BeforeSwapAsync = null;
		}
		fixture.Recent = null;
		DataStorePartitionValue value = (await fixture.Partition.ReadWithoutRefreshAsync(Key, default))!.Value;
		value.AsObject(out DataStoreRefRecord actual);
		Assert.AreEqual(recreated.Metadata.MutationId, actual.Metadata.MutationId);
		Assert.IsFalse(value.IsFinalized, "A refresh of the deleted incarnation must not finalize its recreation.");
	}

	[TestMethod]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task DiskSpoolFitsSerializedInputBudgetAsync(int engine)
	{
		await using Fixture fixture = new(engine);
		fixture.Settings.DiskBackedRebuild.Enabled = true;
		byte[] body = new byte[32768];
		DataStoreRefRecord newer = ReplayRecord(2, 2) with { Blob = body, BlobHash = BlobId.FromBlob(body).AsIoHash() };
		DataStoreRefRecord older = ReplayRecord(1, 1, true) with { Blob = Array.Empty<byte>(), BlobHash = BlobId.FromBlob(Array.Empty<byte>()).AsIoHash() };
		byte[] newerBytes = DataStoreRefRecord.Serialize(newer);
		byte[] olderBytes = DataStoreRefRecord.Serialize(older);
		Assert.AreEqual(32814, newerBytes.Length);
		Assert.AreEqual(46, olderBytes.Length);
		fixture.Settings.DiskBackedRebuild.MaxSpoolBytes = newerBytes.Length + olderBytes.Length;
		fixture.Settings.DiskBackedRebuild.MaxConcurrentSpoolBytes = newerBytes.Length + olderBytes.Length;
		Assert.IsTrue(fixture.Settings.DiskBackedRebuild.HasValidLimits());
		DataStoreSegmentId segment = new(0, 1, 1, 1);
		fixture.Entries.Add((segment, Key, newerBytes));
		fixture.Entries.Add((segment, Key, olderBytes));
		await fixture.Partition.EnsureHydrationAsync(default);
		await fixture.Partition.RunGarbageCollectionAsync(default);
		Assert.IsTrue(await fixture.Partition.RebuildIfPendingAsync(default));
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task RebuildPreservesConcurrentReplayFailureAsync(int engine)
	{
		await using Fixture fixture = new(engine);
		DataStoreSegmentId oldSegment = new(0, 1, 1, 1);
		DataStoreSegmentId newSegment = new(0, 2, 1, 1);
		fixture.Entries.Add((oldSegment, Key, DataStoreRefRecord.Serialize(ReplayRecord(1, 1))));
		await fixture.Partition.EnsureHydrationAsync(default);
		await fixture.Partition.RunGarbageCollectionAsync(default);
		fixture.Entries.Add((newSegment, Key, DataStoreRefRecord.Serialize(ReplayRecord(1, 2))));
		TaskCompletionSource entered = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		fixture.BeforeEnumerate = () =>
		{
			entered.TrySetResult();
			return release.Task;
		};
		Task incremental = fixture.Partition.IncrementallyHydrateAsync(newSegment, default);
		try
		{
			await entered.Task.WaitAsync(TimeSpan.FromSeconds(10));
			fixture.BeforeEnumerate = null;
			fixture.Entries.RemoveAt(1);
			DataStoreRebuildTestHooks.BeforeSwapAsync = async () =>
			{
				release.TrySetResult();
				await Assert.ThrowsExactlyAsync<System.IO.InvalidDataException>(() => incremental.WaitAsync(TimeSpan.FromSeconds(10)));
				Assert.IsTrue(fixture.Partition.IsDegraded, "Incremental failure should first mark the partition incomplete.");
			};
			Assert.IsTrue(await fixture.Partition.RebuildIfPendingAsync(default).WaitAsync(TimeSpan.FromSeconds(10)));
			Assert.IsTrue(fixture.Partition.IsDegraded, "A rebuild of an older snapshot must not clear a newer failure.");
			DataStoreRebuildTestHooks.BeforeSwapAsync = null;
			await fixture.Partition.RunGarbageCollectionAsync(default);
			Assert.IsTrue(await fixture.Partition.RebuildIfPendingAsync(default));
			Assert.IsFalse(fixture.Partition.IsDegraded, "A later complete rebuild must still restore completeness.");
		}
		finally
		{
			release.TrySetResult();
			DataStoreRebuildTestHooks.BeforeSwapAsync = null;
			fixture.BeforeEnumerate = null;
			try
			{
				await incremental.WaitAsync(TimeSpan.FromSeconds(10));
			}
			catch (System.IO.InvalidDataException)
			{
				// The expected injected conflict is asserted above.
			}
		}
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	[DataRow(3)]
	public async Task RebuildConflictLogsTheDirtyKeyAsync(int engine)
	{
		await using Fixture fixture = new(engine);
		DataStoreSegmentId segment = new(0, 1, 1, 1);
		DataStoreRefRecord local = ReplayRecord(3, 2);
		fixture.Entries.Add((segment, Key, DataStoreRefRecord.Serialize(ReplayRecord(1, 1))));
		await fixture.Partition.EnsureHydrationAsync(default);
		fixture.Entries.Add((segment, Key, DataStoreRefRecord.Serialize(ReplayRecord(3, 3))));
		await fixture.Partition.RunGarbageCollectionAsync(default);
		DataStoreRebuildTestHooks.BeforeSwapAsync = () => fixture.Partition.InsertAsync(Key, local, false, default);
		try
		{
			await Assert.ThrowsExactlyAsync<InvalidDataException>(() => fixture.Partition.RebuildIfPendingAsync(default));
		}
		finally
		{
			DataStoreRebuildTestHooks.BeforeSwapAsync = null;
		}
		string message = fixture.Logger.Invocations.Last(invocation => invocation.Method.Name == "Log" && (LogLevel)invocation.Arguments[0] == LogLevel.Error).Arguments[2].ToString()!;
		StringAssert.Contains(message, Key.ToString(), StringComparison.Ordinal);
		StringAssert.Contains(message, "reconciling", StringComparison.Ordinal);
		Assert.IsNotNull(fixture.Partition.GetPendingRebuild());
		fixture.Recent = null;
		CollectionAssert.AreEqual(DataStoreRefRecord.Serialize(local), (await fixture.Partition.ReadWithoutRefreshAsync(Key, default))!.Value.GetFirstRow());
	}

	private static DataStoreRefRecord ReplayRecord(byte mutation, byte content, bool finalized = false, bool deleted = false)
	{
		byte[] id = new byte[12];
		id[^1] = mutation;
		byte[] payload = deleted ? Array.Empty<byte>() : new[] { content };
		return new DataStoreRefRecord
		{
			Blob = payload,
			BlobHash = deleted ? default : BlobId.FromBlob(payload).AsIoHash(),
			Metadata = new(new CbObjectId(id), new DateTime(2026, 1, 1, 0, 0, 0, DateTimeKind.Utc).Ticks, deleted, finalized),
		};
	}

	private static async Task AssertReplayAsync(Fixture fixture, DataStoreRefRecord expected, DateTime written)
	{
		DataStorePartitionValue? value = await fixture.Partition.ReadWithoutRefreshAsync(Key, default);
		Assert.IsNotNull(value);
		value.Value.AsObject(out DataStoreRefRecord actual);
		Assert.AreEqual(expected.BlobHash, actual.BlobHash);
		Assert.AreEqual(expected.Metadata, actual.Metadata);
		Assert.AreEqual(expected.Metadata.IsFinalized, value.Value.IsFinalized);
		Assert.AreEqual(written, value.Value.LastLogWriteTimeUtc);
		CollectionAssert.AreEqual(expected.Blob, actual.Blob);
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
			(DataStoreSegmentId, DataStorePartitionKey, byte[])[] entries = fixture.Entries.ToArray();
			Func<Task>? beforeEnumerate = fixture.BeforeEnumerate;
			return beforeEnumerate == null ? entries.ToAsyncEnumerable() : EnumerateAfterGateAsync(entries, beforeEnumerate);
		}
		private static async IAsyncEnumerable<(DataStoreSegmentId, DataStorePartitionKey, byte[])> EnumerateAfterGateAsync(
			(DataStoreSegmentId, DataStorePartitionKey, byte[])[] entries, Func<Task> beforeEnumerate)
		{
			await beforeEnumerate();
			foreach ((DataStoreSegmentId, DataStorePartitionKey, byte[]) entry in entries)
			{
				yield return entry;
			}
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
		public async Task InsertAsync(DataStorePartitionKey key, byte[] data, CancellationToken cancellationToken = default)
		{
			if (fixture.BeforeInsert != null)
			{
				await fixture.BeforeInsert();
			}
			fixture.Appends.Add(data);
			fixture.Recent = data;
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
		public Mock<ILogger> Logger { get; } = new();
		public NamespacePolicy Policy { get; } = new NamespacePolicy { AllowOverwritesOfRefs = false };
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
		public Func<Task>? BeforeInsert { get; set; }
		public Func<Task>? BeforeEnumerate { get; set; }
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
			Mock<ILoggerFactory> loggerFactory = new();
			loggerFactory.Setup(factory => factory.CreateLogger(It.IsAny<string>())).Returns(Logger.Object);
			services.AddSingleton<ILogger<DataStoreTablePartition<DataStoreRefRecord>>>(new Logger<DataStoreTablePartition<DataStoreRefRecord>>(loggerFactory.Object));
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
				TracerProvider.Default.GetTracer("ref-storage-tests"), Mock.Of<INamespacePolicyResolver>(r => r.GetPoliciesForNs(Ns) == Policy), options);
		}

		public Task PutAsync(DataStoreRefRecord record, bool finalized, bool overwrite = false, CancellationToken cancellationToken = default)
			=> References.PutAsync(Ns, Bucket, Ref, BlobId.FromIoHash(record.BlobHash), record.Blob, finalized, overwrite, cancellationToken);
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
