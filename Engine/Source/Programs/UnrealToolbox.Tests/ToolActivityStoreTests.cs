// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public sealed class ToolActivityStoreTests : IDisposable
	{
		readonly DirectoryReference _root = new DirectoryReference(Path.Combine(Path.GetTempPath(), "Toolbox.Manage.Tests", Guid.NewGuid().ToString("N")));
		FileReference FilePath => FileReference.Combine(_root, "ToolActivity.json");
		static readonly DateTimeOffset s_time = new DateTimeOffset(2026, 10, 23, 12, 0, 0, TimeSpan.Zero);

		static ToolActivityRecord Record(string tool = "doctor", int seconds = 0, Guid? id = null)
			=> new ToolActivityRecord(id ?? Guid.NewGuid(), new ToolId(tool), ToolActivityKind.Update, ToolActivityOrigin.Automatic,
				s_time.AddSeconds(seconds), s_time.AddSeconds(seconds + 1), s_time.AddSeconds(seconds + 1), "1.0", "2.0", "External", ToolActivityOutcome.Succeeded, ToolActivityReason.None);

		[Fact]
		public async Task AcknowledgedRecordsSurviveRestartAndRepeatedIdsUpdateOneOperation()
		{
			Guid id = Guid.NewGuid();
			await using (ToolActivityStore store = new ToolActivityStore(FilePath, NullLogger<ToolActivityStore>.Instance))
			{
				store.Record(Record(id: id) with { Outcome = ToolActivityOutcome.Unconfirmed, CompletedAtUtc = null });
				store.Record(Record(id: id));
				store.Record(Record(seconds: 20));
				await store.FlushAsync();
			}
			await using ToolActivityStore restarted = new ToolActivityStore(FilePath, NullLogger<ToolActivityStore>.Instance);
			await restarted.Initialized;
			Assert.Null(restarted.Error);
			ToolActivityRecord[] records = restarted.GetRecords(new ToolId("doctor")).ToArray();
			Assert.Equal(2, records.Length);
			Assert.True(records[0].StartedAtUtc > records[1].StartedAtUtc);
			Assert.Equal(ToolActivityOutcome.Succeeded, Assert.Single(records.Where(record => record.OperationId == id)).Outcome);
		}

		[Fact]
		public async Task CorruptHistoryIsPreservedWhileSessionRecordsRemainAvailableAndReloadCanRecover()
		{
			DirectoryReference.CreateDirectory(_root);
			await File.WriteAllTextAsync(FilePath.FullName, "{unreadable");
			await using ToolActivityStore store = new ToolActivityStore(FilePath, NullLogger<ToolActivityStore>.Instance);
			await store.Initialized;
			store.Record(Record());
			await store.FlushAsync();
			Assert.NotNull(store.Error);
			Assert.Single(store.GetRecords(new ToolId("doctor")));
			Assert.Equal("{unreadable", await File.ReadAllTextAsync(FilePath.FullName));
			await File.WriteAllTextAsync(FilePath.FullName, "[]");
			await store.ReloadAsync(CancellationToken.None);
			await store.FlushAsync();
			Assert.Null(store.Error);
			Assert.Contains("doctor", await File.ReadAllTextAsync(FilePath.FullName));
		}

		[Fact]
		public async Task FailedWritesAndThrowingSubscribersDoNotLoseHistoryOrEscapeIntoTheOperation()
		{
			bool fail = true;
			await using ToolActivityStore store = new ToolActivityStore(FilePath, NullLogger<ToolActivityStore>.Instance, async (file, data, token) =>
			{
				if (fail)
				{
					throw new IOException("Fixture write failure");
				}
				await FileTransaction.WriteAllBytesAsync(file, data, token);
			});
			store.Changed += () => throw new InvalidOperationException("Fixture subscriber failure");
			store.Record(Record());
			await store.FlushAsync();
			Assert.NotNull(store.Error);
			Assert.Single(store.GetRecords(new ToolId("doctor")));
			fail = false;
			store.Record(Record(seconds: 10));
			await store.FlushAsync();
			Assert.Null(store.Error);
			using JsonDocument saved = JsonDocument.Parse(await File.ReadAllTextAsync(FilePath.FullName));
			Assert.Equal(2, saved.RootElement.GetArrayLength());
		}

		[Fact]
		public async Task ARecordAdmittedDuringAFailedWriteIsSavedWithoutAnotherRecordOrReload()
		{
			TaskCompletionSource entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int attempts = 0;
			await using (ToolActivityStore store = new ToolActivityStore(FilePath, NullLogger<ToolActivityStore>.Instance, async (file, data, token) =>
			{
				if (Interlocked.Increment(ref attempts) == 2)
				{
					entered.TrySetResult();
					await release.Task;
					throw new IOException("Fixture transient write failure");
				}
				await FileTransaction.WriteAllBytesAsync(file, data, token);
			}))
			{
				store.Record(Record());
				await store.FlushAsync();
				store.Record(Record(seconds: 10));
				try
				{
					await entered.Task.WaitAsync(TimeSpan.FromSeconds(10));
					store.Record(Record(seconds: 20));
				}
				finally
				{
					release.TrySetResult();
				}
				await store.FlushAsync().WaitAsync(TimeSpan.FromSeconds(10));
				Assert.Null(store.Error);
				Assert.Equal(3, attempts);
			}
			await using ToolActivityStore restarted = new ToolActivityStore(FilePath, NullLogger<ToolActivityStore>.Instance);
			await restarted.Initialized;
			Assert.Equal(3, restarted.GetRecords(new ToolId("doctor")).Count);
		}

		[Fact]
		public async Task FailedWritesDoNotRetryAnUnchangedGeneration()
		{
			TaskCompletionSource entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int attempts = 0;
			await using ToolActivityStore store = new ToolActivityStore(FilePath, NullLogger<ToolActivityStore>.Instance, async (file, data, token) =>
			{
				int attempt = Interlocked.Increment(ref attempts);
				if (attempt == 1)
				{
					entered.TrySetResult();
					await release.Task;
				}
				if (attempt <= 2)
				{
					throw new IOException("Fixture repeated write failure");
				}
				await FileTransaction.WriteAllBytesAsync(file, data, token);
			});
			store.Record(Record());
			try
			{
				await entered.Task.WaitAsync(TimeSpan.FromSeconds(10));
				store.Record(Record(seconds: 10));
			}
			finally
			{
				release.TrySetResult();
			}
			await store.FlushAsync().WaitAsync(TimeSpan.FromSeconds(10));
			Assert.Equal(2, attempts);
			Assert.NotNull(store.Error);
			Assert.False(File.Exists(FilePath.FullName));
			store.Record(Record(seconds: 20));
			await store.FlushAsync().WaitAsync(TimeSpan.FromSeconds(10));
			Assert.Equal(3, attempts);
			Assert.Null(store.Error);
			using JsonDocument saved = JsonDocument.Parse(await File.ReadAllTextAsync(FilePath.FullName));
			Assert.Equal(3, saved.RootElement.GetArrayLength());
		}

		[Fact]
		public async Task ARecordAdmittedDuringInitialLoadPreservesBothOldAndNewOperations()
		{
			await using (ToolActivityStore original = new ToolActivityStore(FilePath, NullLogger<ToolActivityStore>.Instance))
			{
				original.Record(Record());
				await original.FlushAsync();
			}
			await using ToolActivityStore store = new ToolActivityStore(FilePath, NullLogger<ToolActivityStore>.Instance);
			store.Record(Record(seconds: 10));
			await store.FlushAsync();
			Assert.Equal(2, store.GetRecords(new ToolId("doctor")).Count);
		}

		[Fact]
		public async Task RetentionBoundsMemoryAndDiskAndNeverPersistsLocalTools()
		{
			await using ToolActivityStore store = new ToolActivityStore(FilePath, NullLogger<ToolActivityStore>.Instance);
			for (int index = 0; index < 5101; index++)
			{
				store.Record(Record("tool-" + (index % 51), index));
			}
			store.Record(Record("local-doctor", 10000));
			await store.FlushAsync();
			Assert.Empty(store.GetRecords(new ToolId("local-doctor")));
			Assert.Equal(5000, Enumerable.Range(0, 51).Sum(index => store.GetRecords(new ToolId("tool-" + index)).Count));
			Assert.All(Enumerable.Range(0, 51), index => Assert.InRange(store.GetRecords(new ToolId("tool-" + index)).Count, 0, 100));
			using JsonDocument saved = JsonDocument.Parse(await File.ReadAllTextAsync(FilePath.FullName));
			Assert.Equal(5000, saved.RootElement.GetArrayLength());
		}

		[Fact]
		public async Task ConcurrentRecordsAreNotLost()
		{
			await using ToolActivityStore store = new ToolActivityStore(FilePath, NullLogger<ToolActivityStore>.Instance);
			Parallel.For(0, 100, index => store.Record(Record(seconds: index)));
			await store.FlushAsync();
			Assert.Equal(100, store.GetRecords(new ToolId("doctor")).Select(record => record.OperationId).Distinct().Count());
			string json = await File.ReadAllTextAsync(FilePath.FullName);
			Assert.DoesNotContain("arguments", json, StringComparison.OrdinalIgnoreCase);
			Assert.DoesNotContain("profile", json, StringComparison.OrdinalIgnoreCase);
		}

		public void Dispose()
		{
			if (DirectoryReference.Exists(_root))
			{
				Directory.Delete(_root.FullName, true);
			}
		}
	}
}
