// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;

namespace Jupiter.Tests.Unit;

[TestClass]
public class GalileoRepairTelemetryTests
{
	private static readonly NamespaceId s_namespace = new NamespaceId("galileo-telemetry");
	private static readonly BucketId s_bucket = new BucketId("bucket");
	private static readonly RefId s_ref = new RefId(new string('1', 40));
	private static readonly BlobId s_blob = new BlobId(new string('2', 40));
	private static readonly ContentId s_contentId = new ContentId(new string('3', 40));

	[TestMethod]
	[DataRow("blob", "success")]
	[DataRow("blob", "async")]
	[DataRow("blob", "sync")]
	[DataRow("blob", "cancel")]
	[DataRow("cid", "success")]
	[DataRow("cid", "async")]
	[DataRow("cid", "sync")]
	[DataRow("cid", "cancel")]
	[DataRow("ref", "success")]
	[DataRow("ref", "async")]
	[DataRow("ref", "sync")]
	[DataRow("ref", "cancel")]
	public async Task ExecutedRepairHasOneTerminalOutcomeAsync(string kind, string outcome)
	{
		await using GalileoTelemetryCapture telemetry = new();
		RepairLogs logs = new();
		Exception failure = outcome == "cancel" ? new OperationCanceledException("Repair canceled") : new InvalidOperationException("Repair failed");
		Func<Task> read = CreateRead(kind, telemetry, logs, WriteAsync);
		await read();
		await telemetry.DrainAsync();

		bool success = outcome == "success";
		telemetry.AssertCounts(kind, s_namespace.ToString(), 1, 1, success ? 1 : 0, success ? 0 : 1);
		Assert.AreEqual(success ? 0 : 1, logs.Entries.Count);
		if (!success)
		{
			LogEntry entry = logs.Entries.Single();
			Assert.AreEqual(LogLevel.Error, entry.Level);
			Assert.AreSame(failure, entry.Exception);
			Assert.AreEqual(s_namespace, entry.Properties["Namespace"]);
			string key = kind == "blob" ? "Blob" : kind == "cid" ? "ContentId" : "Ref";
			Assert.AreEqual(kind == "blob" ? s_blob.ToString() : kind == "cid" ? s_contentId.ToString() : s_ref.ToString(), entry.Properties[key]!.ToString());
			if (kind == "ref")
			{
				Assert.AreEqual(s_bucket, entry.Properties["Bucket"]);
			}
		}

		Task WriteAsync()
		{
			if (outcome == "sync")
			{
				throw failure;
			}
			return CompleteAsync();
		}

		async Task CompleteAsync()
		{
			await Task.Yield();
			if (outcome != "success")
			{
				throw failure;
			}
		}
	}

	[TestMethod]
	[DataRow("blob")]
	[DataRow("cid")]
	[DataRow("ref")]
	public async Task ComparisonsWithoutRepairHaveNoAttemptsAsync(string kind)
	{
		foreach (string scenario in new[] { "matched", "disabled", "writeOnly", "missingPrimary", "failed", "incomplete", "unselected" })
		{
			await using GalileoTelemetryCapture telemetry = new();
			RepairLogs logs = new();
			Exception? readFailure = scenario == "failed" ? new InvalidOperationException("Shadow read failed") :
				scenario == "incomplete" ? new PartitionStateIncompleteException(TableType.Ref, new KeyspaceId("test"), "prefix") : null;
			// For Blob, missingPrimary exercises the non-repairable mismatch direction.
			Func<Task> read = CreateRead(kind, telemetry, logs, () => throw new AssertFailedException("Unexpected repair"),
				primary: scenario != "missingPrimary", secondary: scenario is "matched" or "missingPrimary",
				repair: scenario != "disabled" && (scenario != "unselected" || kind == "cid"), writeOnly: scenario == "writeOnly",
				readFailure: readFailure, selectCid: scenario != "unselected");
			await read();
			await telemetry.DrainAsync();
			int mismatches = scenario is "disabled" or "unselected" || (scenario == "missingPrimary" && kind == "blob") ? 1 : 0;
			telemetry.AssertCounts(kind, s_namespace.ToString(), mismatches, 0, 0, 0);
			Assert.AreEqual(0, telemetry.ScheduledCount, scenario);
			Assert.AreEqual(readFailure == null || scenario == "writeOnly" ? 0 : 1, logs.Entries.Count, scenario);
		}
	}

	[TestMethod]
	[DataRow("blob")]
	[DataRow("cid")]
	[DataRow("ref")]
	public async Task CanceledComparisonDoesNotCountAsRepairAsync(string kind)
	{
		await using GalileoTelemetryCapture telemetry = new();
		using CancellationTokenSource cancellation = new();
		await cancellation.CancelAsync();
		RepairLogs logs = new();
		Func<Task> read = CreateRead(kind, telemetry, logs, () => throw new AssertFailedException("Unexpected repair"),
			readFailure: new OperationCanceledException(cancellation.Token), cancellationToken: cancellation.Token);
		if (kind == "cid")
		{
			await Assert.ThrowsAsync<OperationCanceledException>(read);
		}
		else
		{
			await read();
		}
		await telemetry.DrainAsync();
		telemetry.AssertCounts(kind, s_namespace.ToString(), 0, 0, 0, 0);
		Assert.AreEqual(0, telemetry.ScheduledCount);
		Assert.AreEqual(0, logs.Entries.Count);
	}

	[TestMethod]
	public async Task ConcurrentMixedRepairsAreAccountedForAsync()
	{
		await using GalileoTelemetryCapture telemetry = new();
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource started = new(TaskCreationOptions.RunContinuationsAsynchronously);
		RepairLogs logs = new();
		int writes = 0;
		List<Task> reads = new();
		try
		{
			foreach (string kind in new[] { "blob", "cid", "ref" })
			{
				for (int index = 0; index < 8; index++)
				{
					bool fail = index % 2 == 0;
					Func<Task> read = CreateRead(kind, telemetry, logs, async () =>
					{
						if (Interlocked.Increment(ref writes) == 24)
						{
							started.TrySetResult();
						}
						await release.Task;
						if (fail)
						{
							throw new InvalidOperationException("Repair failed");
						}
					});
					reads.Add(Task.Run(read));
				}
			}
			await Task.WhenAll(reads).WaitAsync(TimeSpan.FromSeconds(10));
			await started.Task.WaitAsync(TimeSpan.FromSeconds(10));
			foreach (string kind in new[] { "blob", "cid", "ref" })
			{
				telemetry.AssertCounts(kind, s_namespace.ToString(), 8, 8, 0, 0);
			}
		}
		finally
		{
			release.TrySetResult();
			await Task.WhenAll(reads);
			await telemetry.DrainAsync();
		}
		foreach (string kind in new[] { "blob", "cid", "ref" })
		{
			telemetry.AssertCounts(kind, s_namespace.ToString(), 8, 8, 4, 4);
		}
		Assert.AreEqual(12, logs.Entries.Count);
		Assert.IsTrue(logs.Entries.All(entry => entry.Level == LogLevel.Error));
	}

	private static Func<Task> CreateRead(string kind, GalileoTelemetryCapture telemetry, RepairLogs logs, Func<Task> write,
		bool primary = true, bool secondary = false, bool repair = true, bool writeOnly = false, Exception? readFailure = null,
		bool selectCid = true, CancellationToken cancellationToken = default)
	{
		IOptionsMonitor<GalileoSettings> settings = Mock.Of<IOptionsMonitor<GalileoSettings>>(options => options.CurrentValue == new GalileoSettings { Repair = repair, WriteOnly = writeOnly });
		if (kind == "blob")
		{
			Mock<IBlobIndex> scylla = new(MockBehavior.Strict), datastore = new(MockBehavior.Strict);
			scylla.Setup(store => store.BlobExistsInRegionAsync(s_namespace, s_blob, null, It.IsAny<CancellationToken>())).ReturnsAsync(primary);
			datastore.Setup(store => store.BlobExistsInRegionAsync(s_namespace, s_blob, null, It.IsAny<CancellationToken>()))
				.Returns(() => readFailure == null ? Task.FromResult(secondary) : Task.FromException<bool>(readFailure));
			datastore.Setup(store => store.AddBlobToIndexAsync(s_namespace, s_blob, 0, null, CancellationToken.None)).Returns(write);
			GalileoBlobIndex store = new(scylla.Object, datastore.Object, settings, logs, telemetry.Telemetry, telemetry.Run);
			return async () => Assert.AreEqual(primary, await store.BlobExistsInRegionAsync(s_namespace, s_blob, cancellationToken: cancellationToken));
		}
		if (kind == "ref")
		{
			Mock<IReferencesStore> scylla = new(MockBehavior.Strict), datastore = new(MockBehavior.Strict);
			RefRecord record = new(s_namespace, s_bucket, s_ref, DateTime.UtcNow, [1, 2], s_blob, true);
			scylla.Setup(store => store.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>())).ReturnsAsync(primary ? record : null);
			datastore.Setup(store => store.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>()))
				.Returns(() => readFailure == null ? Task.FromResult(secondary ? record : null) : Task.FromException<RefRecord?>(readFailure));
			datastore.Setup(store => store.PutAsync(s_namespace, s_bucket, s_ref, s_blob, It.IsAny<byte[]>(), true, true, CancellationToken.None)).Returns(write);
			GalileoReferencesStore store = new(scylla.Object, datastore.Object, settings, logs, telemetry.Telemetry, telemetry.Run);
			return async () => Assert.AreSame(primary ? record : null, await store.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, cancellationToken));
		}
		Mock<IContentIdStore> primaryStore = new(MockBehavior.Strict), secondaryStore = new(MockBehavior.Strict);
		ContentIdMapping[] mappings = [new ContentIdMapping(1, [s_blob])];
		primaryStore.Setup(store => store.GetContentIdMappingsAsync(s_namespace, s_contentId, It.IsAny<CancellationToken>())).Returns((primary ? mappings : []).ToAsyncEnumerable());
		secondaryStore.Setup(store => store.GetContentIdMappingsAsync(s_namespace, s_contentId, It.IsAny<CancellationToken>())).Returns(ReadMappingsAsync());
		secondaryStore.Setup(store => store.PutAsync(s_namespace, s_contentId, It.IsAny<BlobId[]>(), 1, 0, CancellationToken.None)).Returns(write);
		GalileoContentIdStore combined = new(primaryStore.Object, secondaryStore.Object, settings, logs, telemetry.Telemetry, telemetry.Run);
		Mock<IBlobService> blobs = new();
		blobs.Setup(store => store.ExistsAsync(s_namespace, s_blob, null, false, It.IsAny<CancellationToken>())).ReturnsAsync(true);
		ContentIdResolver resolver = new(combined, blobs.Object);
		return async () =>
		{
			if (selectCid)
			{
				await resolver.ResolveAsync(s_namespace, s_contentId, mustBeContentId: true, cancellationToken: cancellationToken);
			}
			else
			{
				await combined.GetContentIdMappingsAsync(s_namespace, s_contentId, cancellationToken).ToArrayAsync(cancellationToken);
			}
		};

		async IAsyncEnumerable<ContentIdMapping> ReadMappingsAsync()
		{
			await Task.Yield();
			if (readFailure != null)
			{
				throw readFailure;
			}
			if (secondary)
			{
				yield return mappings[0];
			}
		}
	}

	private sealed record LogEntry(LogLevel Level, Exception? Exception, Dictionary<string, object?> Properties);

	private sealed class RepairLogs : ILogger<GalileoBlobIndex>, ILogger<GalileoContentIdStore>, ILogger<GalileoReferencesStore>
	{
		public ConcurrentQueue<LogEntry> Entries { get; } = new();
		public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
		public bool IsEnabled(LogLevel logLevel) => true;
		public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
		{
			Entries.Enqueue(new LogEntry(logLevel, exception, ((IEnumerable<KeyValuePair<string, object?>>)state!).ToDictionary(pair => pair.Key, pair => pair.Value)));
		}
	}
}
