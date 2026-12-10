// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using System.IO;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry.Trace;

namespace Jupiter.Tests.Unit;

[TestClass]
[DoNotParallelize]
public class DataStoreIndependentFlushTests
{
	private static TaskCompletionSource Signal() => new(TaskCreationOptions.RunContinuationsAsynchronously);
	private static readonly TimeSpan s_timeout = TimeSpan.FromSeconds(10);
	private static DataStorePartitionKey Key(byte value)
	{
		byte[] bytes = new byte[DataStorePartitionKey.Length];
		bytes[0] = value;
		return new DataStorePartitionKey(bytes);
	}

	[TestMethod]
	public async Task HostedFlushesUploadAndReplayWhileRetentionDeleteIsBlockedAsync()
	{
		await using Fixture fixture = new(TimeSpan.FromMilliseconds(25));
		IDataStoreTableLog first = fixture.Logs.GetLogFor(new KeyspaceId("test"), TableType.Blob, "first");
		IDataStoreTableLog second = fixture.Logs.GetLogFor(new KeyspaceId("test"), TableType.Blob, "second");
		fixture.Store.Files["Objects/Blob/test/first/expired.bulk"] = (new byte[] { 0 }, DateTime.UtcNow.AddDays(-100));
		TaskCompletionSource entered = Signal(), release = Signal();
		fixture.Store.BeforeDelete = async token =>
		{
			entered.TrySetResult();
			await release.Task.WaitAsync(token);
		};
		try
		{
			await fixture.Host.StartAsync();
			await entered.Task.WaitAsync(s_timeout);
			for (byte batch = 1; batch <= 2; batch++)
			{
				TaskCompletionSource uploaded = Signal();
				int expected = batch * 2;
				fixture.Store.AfterPut = () =>
				{
					if (fixture.Store.Uploads >= expected)
					{
						uploaded.TrySetResult();
					}
				};
				await first.InsertAsync(Key(batch), new byte[] { batch });
				await second.InsertAsync(Key(batch), new byte[] { batch });
				await uploaded.Task.WaitAsync(s_timeout);
			}
			Assert.IsFalse(release.Task.IsCompleted);
			Assert.IsFalse(await fixture.Retention.OnPollAsync(fixture.Retention.State, default), "A second retention sweep must not overlap the blocked one.");
			foreach (string prefix in new[] { "first", "second" })
			{
				using FilesystemDataStoreTableLog reader = fixture.CreateReader(prefix);
				foreach (string path in fixture.Store.Files.Keys.Where(p => p.StartsWith($"Objects/Blob/test/{prefix}/", StringComparison.Ordinal) && !p.EndsWith("expired.bulk", StringComparison.Ordinal)))
				{
					await reader.DownloadLogSegmentAsync(DataStoreSegmentId.Parse(Path.GetFileNameWithoutExtension(path)), default);
				}
				List<byte> values = new();
				await foreach ((DataStoreSegmentId _, DataStorePartitionKey _, byte[] value) in reader.GetEntriesAsync())
				{
					values.Add(value[0]);
				}
				CollectionAssert.AreEquivalent(new byte[] { 1, 2 }, values);
			}
		}
		finally
		{
			release.TrySetResult();
		}
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task FlushSerializationProtectsOldFilesAndAcceptsNewWritesAsync(bool failUpload)
	{
		await using Fixture fixture = new();
		FilesystemDataStoreTableLog log = (FilesystemDataStoreTableLog)fixture.Logs.GetLogFor(new KeyspaceId("test"), TableType.Blob, "first");
		await log.InsertAsync(Key(1), new byte[] { 1 });
		string oldFile = Path.Combine(log.GetStateDirectory().FullName, log.SegmentId + ".bulk");
		File.SetLastWriteTimeUtc(oldFile, DateTime.UtcNow.AddDays(-100));
		Assert.AreEqual(0, await log.RunGarbageCollectionAsync(default), "An expired open writer must be protected.");
		TaskCompletionSource entered = Signal(), release = Signal();
		fixture.Store.BeforePut = async file =>
		{
			if (file.FullName == oldFile)
			{
				File.SetLastWriteTimeUtc(oldFile, DateTime.UtcNow.AddDays(-100));
				entered.TrySetResult();
				await release.Task;
				if (failUpload)
				{
					throw new IOException("injected upload failure");
				}
			}
		};
		Task flush = log.FlushAsync();
		try
		{
			await entered.Task.WaitAsync(s_timeout);
			await log.InsertAsync(Key(2), new byte[] { 2 });
			Task maintenanceFlush = DataStoreFlush.FlushAsync(log, "maintenance");
			Assert.IsFalse(maintenanceFlush.IsCompleted);
			Assert.AreEqual(0, await log.RunGarbageCollectionAsync(default));
			Assert.IsTrue(File.Exists(oldFile), "An upload's source must survive local cleanup.");
			release.TrySetResult();
			if (failUpload)
			{
				await Assert.ThrowsAsync<IOException>(() => flush.WaitAsync(s_timeout));
			}
			else
			{
				await flush.WaitAsync(s_timeout);
			}
			await maintenanceFlush.WaitAsync(s_timeout);
			Assert.AreEqual(1, await log.RunGarbageCollectionAsync(default), "Protection must be released on success and failure.");
			Assert.AreEqual(failUpload ? 1 : 2, fixture.Store.Uploads);
		}
		finally
		{
			release.TrySetResult();
		}
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task RemoteRetentionSkipsUploadsCompletedAfterItsSnapshotAsync(bool uploadStartedBeforeSweep)
	{
		await using Fixture fixture = new();
		FilesystemDataStoreTableLog log = (FilesystemDataStoreTableLog)fixture.Logs.GetLogFor(new KeyspaceId("test"), TableType.Blob, "first");
		await log.InsertAsync(Key(1), new byte[] { 1 });
		DataStoreSegmentId segment = log.SegmentId;
		await log.FlushAsync();
		string remotePath = $"Objects/Blob/test/first/{segment}.bulk";
		byte[] expected = fixture.Store.Files[remotePath].Data;
		fixture.Store.Files[remotePath] = (expected, DateTime.UtcNow.AddDays(-100));
		TaskCompletionSource uploading = Signal(), releaseUpload = Signal(), listed = Signal(), releaseListing = Signal();
		fixture.Store.BeforePut = async _ =>
		{
			uploading.TrySetResult();
			await releaseUpload.Task.WaitAsync(s_timeout);
		};
		fixture.Store.BeforeYield = async (_, token) =>
		{
			listed.TrySetResult();
			await releaseListing.Task.WaitAsync(token);
		};
		Task upload = Task.CompletedTask;
		try
		{
			if (uploadStartedBeforeSweep)
			{
				upload = log.UploadLogSegmentAsync(segment, default);
				await uploading.Task.WaitAsync(s_timeout);
			}
			Task<int> cleanup = log.RunGarbageCollectionAsync(default);
			await listed.Task.WaitAsync(s_timeout);
			if (!uploadStartedBeforeSweep)
			{
				upload = log.UploadLogSegmentAsync(segment, default);
				await uploading.Task.WaitAsync(s_timeout);
			}
			releaseUpload.TrySetResult();
			await upload.WaitAsync(s_timeout);
			releaseListing.TrySetResult();
			await cleanup.WaitAsync(s_timeout);
			Assert.IsTrue(fixture.Store.Files.ContainsKey(remotePath), "An old listing must not delete a completed replacement upload.");
			CollectionAssert.AreEqual(expected, fixture.Store.Files[remotePath].Data);
			fixture.Store.BeforeYield = null;
			fixture.Store.Files[remotePath] = (expected, DateTime.UtcNow.AddDays(-100));
			await log.RunGarbageCollectionAsync(default);
			Assert.IsFalse(fixture.Store.Files.ContainsKey(remotePath), "Upload exclusions must end with the sweep.");
		}
		finally
		{
			releaseUpload.TrySetResult();
			releaseListing.TrySetResult();
		}
	}

	[TestMethod]
	[DataRow(false, false)]
	[DataRow(true, false)]
	[DataRow(false, true)]
	public async Task UploadWaitsForSameSegmentDeletionWhileOtherSegmentsFlushAsync(bool failDelete, bool cancelDelete)
	{
		await using Fixture fixture = new();
		FilesystemDataStoreTableLog log = (FilesystemDataStoreTableLog)fixture.Logs.GetLogFor(new KeyspaceId("test"), TableType.Blob, "first");
		await log.InsertAsync(Key(1), new byte[] { 1 });
		DataStoreSegmentId segment = log.SegmentId;
		await log.FlushAsync();
		string remotePath = $"Objects/Blob/test/first/{segment}.bulk";
		byte[] expected = fixture.Store.Files[remotePath].Data;
		fixture.Store.Files[remotePath] = (expected, DateTime.UtcNow.AddDays(-100));
		TaskCompletionSource deleting = Signal(), releaseDelete = Signal();
		int replacementPuts = 0;
		fixture.Store.BeforePut = file =>
		{
			if (file.Name == segment + ".bulk")
			{
				Interlocked.Increment(ref replacementPuts);
			}
			return Task.CompletedTask;
		};
		fixture.Store.BeforeDelete = async token =>
		{
			deleting.TrySetResult();
			await releaseDelete.Task.WaitAsync(token);
			if (failDelete)
			{
				throw new IOException("injected delete failure");
			}
		};
		using CancellationTokenSource cleanupCancellation = new();
		Task<int> cleanup = log.RunGarbageCollectionAsync(cleanupCancellation.Token);
		try
		{
			await deleting.Task.WaitAsync(s_timeout);
			Task upload = log.UploadLogSegmentAsync(segment, default);
			Assert.AreEqual(0, Volatile.Read(ref replacementPuts), "The replacement PUT must not start before the pending DELETE finishes.");
			Assert.IsFalse(upload.IsCompleted, "A replacement upload must follow deletion of that same path.");
			using CancellationTokenSource cancellation = new();
			Task cancelledUpload = log.UploadLogSegmentAsync(segment, cancellation.Token);
			await cancellation.CancelAsync();
			await Assert.ThrowsAsync<OperationCanceledException>(() => cancelledUpload.WaitAsync(s_timeout));
			await log.InsertAsync(Key(2), new byte[] { 2 });
			await log.FlushAsync().WaitAsync(s_timeout);
			Assert.AreEqual(2, fixture.Store.Uploads, "An unrelated segment must upload while deletion remains blocked.");
			if (cancelDelete)
			{
				await cleanupCancellation.CancelAsync();
			}
			releaseDelete.TrySetResult();
			if (failDelete)
			{
				await Assert.ThrowsAsync<IOException>(() => cleanup.WaitAsync(s_timeout));
			}
			else if (cancelDelete)
			{
				await Assert.ThrowsAsync<OperationCanceledException>(() => cleanup.WaitAsync(s_timeout));
			}
			else
			{
				await cleanup.WaitAsync(s_timeout);
			}
			await upload.WaitAsync(s_timeout);
			CollectionAssert.AreEqual(expected, fixture.Store.Files[remotePath].Data);
			fixture.Store.BeforeDelete = null;
			fixture.Store.Files[remotePath] = (expected, DateTime.UtcNow.AddDays(-100));
			await log.RunGarbageCollectionAsync(default);
			Assert.IsFalse(fixture.Store.Files.ContainsKey(remotePath), "Delete coordination must be released on success and failure.");
		}
		finally
		{
			releaseDelete.TrySetResult();
		}
	}

	[TestMethod]
	public async Task FailedFlushDoesNotSkipOtherLogsAndPublishesPartialFailureAsync()
	{
		await using Fixture fixture = new();
		List<string?> outcomes = new();
		using MeterListener listener = new();
		listener.InstrumentPublished = (instrument, meterListener) =>
		{
			if (instrument.Name == "datastore.flush.sweep.duration")
			{
				meterListener.EnableMeasurementEvents(instrument);
			}
		};
		listener.SetMeasurementEventCallback<double>((_, _, tags, _) => outcomes.Add(tags.ToArray().Single(t => t.Key == "outcome").Value as string));
		listener.Start();
		foreach (string prefix in new[] { "bad", "good" })
		{
			await fixture.Logs.GetLogFor(new KeyspaceId("test"), TableType.Blob, prefix).InsertAsync(Key(1), new byte[] { 1 });
		}
		fixture.Store.BeforePut = file => file.Directory!.Name == "bad" ? Task.FromException(new IOException("injected")) : Task.CompletedTask;
		await fixture.Logs.OnPollAsync(fixture.Logs.State, default);
		Assert.AreEqual(1, fixture.Store.Uploads);
		CollectionAssert.AreEqual(new[] { "partial_failure" }, outcomes);
	}

	[TestMethod]
	public async Task DirectStopJoinsRetentionBeforeFinalFlushEvenWithExpiredDeadlineAsync()
	{
		await using Fixture fixture = new();
		IDataStoreTableLog log = fixture.Logs.GetLogFor(new KeyspaceId("test"), TableType.Blob, "first");
		await log.InsertAsync(Key(1), new byte[] { 1 });
		TaskCompletionSource entered = Signal(), cancelled = Signal(), release = Signal();
		fixture.Tables.Setup(x => x.RunGarbageCollectionAsync(It.IsAny<TableType>(), It.IsAny<KeyspaceId>(), It.IsAny<string>(), It.IsAny<CancellationToken>()))
			.Returns(async (TableType _, KeyspaceId _, string _, CancellationToken token) =>
			{
				using CancellationTokenRegistration registration = token.Register(() => cancelled.TrySetResult());
				entered.TrySetResult();
				await release.Task;
			});
		Task poll = fixture.Retention.OnPollAsync(fixture.Retention.State, default);
		await entered.Task.WaitAsync(s_timeout);
		using CancellationTokenSource deadline = new();
		await deadline.CancelAsync();
		Task stop = fixture.Logs.StopAsync(deadline.Token);
		try
		{
			await cancelled.Task.WaitAsync(s_timeout);
			Assert.IsFalse(stop.IsCompleted);
			Assert.AreEqual(0, fixture.Store.Uploads);
		}
		finally
		{
			release.TrySetResult();
		}
		await poll.WaitAsync(s_timeout);
		await stop.WaitAsync(s_timeout);
		Assert.AreEqual(1, fixture.Store.Uploads);
		await fixture.Logs.StopAsync(default);
		Assert.AreEqual(1, fixture.Store.Uploads);
		Assert.IsFalse(await fixture.Logs.OnPollAsync(fixture.Logs.State, default));
		Assert.IsFalse(await fixture.Retention.OnPollAsync(fixture.Retention.State, default));
	}

	[TestMethod]
	public async Task DisabledWorkersDoNotFlushOrCollectAsync()
	{
		await using Fixture fixture = new(enabled: false);
		await fixture.Logs.GetLogFor(new KeyspaceId("test"), TableType.Blob, "first").InsertAsync(Key(1), new byte[] { 1 });
		await fixture.Host.StartAsync();
		Assert.IsFalse(await fixture.Logs.OnPollAsync(fixture.Logs.State, default));
		Assert.IsFalse(await fixture.Retention.OnPollAsync(fixture.Retention.State, default));
		fixture.Tables.Verify(x => x.RunGarbageCollectionAsync(It.IsAny<TableType>(), It.IsAny<KeyspaceId>(), It.IsAny<string>(), It.IsAny<CancellationToken>()), Times.Never);
		Assert.AreEqual(0, fixture.Store.Uploads);
	}

	[TestMethod]
	public async Task ReconciliationFailureDoesNotStartRetentionAsync()
	{
		await using Fixture fixture = new();
		fixture.Tables.Setup(x => x.GetLocalTableTypes()).Throws(new IOException("injected startup failure"));
		await Assert.ThrowsAsync<IOException>(() => fixture.Host.StartAsync());
		fixture.Tables.Verify(x => x.RunGarbageCollectionAsync(It.IsAny<TableType>(), It.IsAny<KeyspaceId>(), It.IsAny<string>(), It.IsAny<CancellationToken>()), Times.Never);
	}

	[TestMethod]
	public async Task RetentionFailureStillAttemptsEveryLogAsync()
	{
		await using Fixture fixture = new();
		foreach (string prefix in new[] { "bad", "good" })
		{
			fixture.Logs.GetLogFor(new KeyspaceId("test"), TableType.Blob, prefix);
		}
		List<string> attempted = new();
		fixture.Tables.Setup(x => x.RunGarbageCollectionAsync(It.IsAny<TableType>(), It.IsAny<KeyspaceId>(), It.IsAny<string>(), It.IsAny<CancellationToken>()))
			.Returns((TableType _, KeyspaceId _, string prefix, CancellationToken _) =>
			{
				attempted.Add(prefix);
				return prefix == "bad" ? Task.FromException(new IOException("injected retention failure")) : Task.CompletedTask;
			});
		await fixture.Retention.OnPollAsync(fixture.Retention.State, default);
		CollectionAssert.AreEquivalent(new[] { "bad", "good" }, attempted);
	}

	[TestMethod]
	public async Task StopJoinsDirectFlushAndRejectsOverlappingSweepsAsync()
	{
		await using Fixture fixture = new();
		await fixture.Logs.GetLogFor(new KeyspaceId("test"), TableType.Blob, "first").InsertAsync(Key(1), new byte[] { 1 });
		TaskCompletionSource entered = Signal(), release = Signal();
		fixture.Store.BeforePut = async _ =>
		{
			entered.TrySetResult();
			await release.Task;
		};
		Task poll = fixture.Logs.OnPollAsync(fixture.Logs.State, default);
		try
		{
			await entered.Task.WaitAsync(s_timeout);
			Assert.IsFalse(await fixture.Logs.OnPollAsync(fixture.Logs.State, default));
			Task stop = fixture.Logs.StopAsync(default);
			Assert.IsFalse(stop.IsCompleted);
			release.TrySetResult();
			await poll.WaitAsync(s_timeout);
			await stop.WaitAsync(s_timeout);
			Assert.AreEqual(1, fixture.Store.Uploads);
		}
		finally
		{
			release.TrySetResult();
		}
	}

	[TestMethod]
	public async Task SweepAgeSurvivesBlockedWorkAndMeterIsReleasedOnStopAsync()
	{
		using MeterListener listener = new();
		List<double> ages = new();
		listener.InstrumentPublished = (instrument, meterListener) =>
		{
			if (instrument.Name == "datastore.test.sweep.age")
			{
				meterListener.EnableMeasurementEvents(instrument);
			}
		};
		listener.SetMeasurementEventCallback<double>((_, value, _, _) => ages.Add(value));
		listener.Start();
		using (DataStoreSweep sweep = new("datastore.test.sweep"))
		{
			sweep.Start();
			Assert.IsTrue(sweep.TryBegin());
			listener.RecordObservableInstruments();
			Assert.IsFalse(sweep.TryBegin());
			Task stop = sweep.StopAsync();
			Assert.IsFalse(stop.IsCompleted);
			listener.RecordObservableInstruments();
			Assert.IsTrue(ages[1] >= ages[0]);
			sweep.End("cancelled");
			await stop;
			Assert.IsFalse(sweep.TryBegin());
		}
		int count = ages.Count;
		listener.RecordObservableInstruments();
		Assert.AreEqual(count, ages.Count, "Disposed sweep callbacks must not retain services.");
	}

	private sealed class Fixture : IAsyncDisposable
	{
		private readonly string _root = Directory.CreateTempSubdirectory("datastore-independent-flush-").FullName;
		public TestObjectStore Store { get; } = new();
		public Mock<IDataStoreTableService> Tables { get; } = new();
		public IHost Host { get; }
		public DataStoreTableLogService Logs { get; }
		public DataStoreRetentionService Retention { get; }

		public Fixture(TimeSpan? interval = null, bool enabled = true)
		{
			Host = new HostBuilder().ConfigureServices(services =>
			{
				services.AddLogging();
				services.Configure<DataStoreSettings>(settings =>
				{
					settings.Enabled = enabled;
					settings.RootDir = _root;
				});
				services.Configure<UnrealCloudDDCSettings>(settings => settings.DataStoreImplementation = UnrealCloudDDCSettings.DataStoreImplementations.Filesystem);
				services.Configure<GCSettings>(_ => { });
				services.AddSingleton<IDataStoreObjectStore>(Store);
				services.AddSingleton(Mock.Of<ICloudEventSource>());
				services.AddSingleton(Mock.Of<INamespacePolicyResolver>());
				services.AddSingleton(TracerProvider.Default.GetTracer("independent-flush-tests"));
				services.AddSingleton(Tables.Object);
				services.AddSingleton<DataStoreSpeculativeHydrationService>();
				services.AddSingleton<IDataStoreTableLogService>(p => new DataStoreTableLogService(p, Store, p.GetRequiredService<ICloudEventSource>(),
					p.GetRequiredService<IOptionsMonitor<DataStoreSettings>>(), p.GetRequiredService<IOptionsMonitor<UnrealCloudDDCSettings>>(),
					p.GetRequiredService<ILogger<DataStoreTableLogService>>(), p.GetRequiredService<Tracer>(), interval ?? TimeSpan.FromMinutes(5)));
				services.AddHostedService(p => (DataStoreTableLogService)p.GetRequiredService<IDataStoreTableLogService>());
				services.AddSingleton<DataStoreRetentionService>();
				services.AddHostedService(p => p.GetRequiredService<DataStoreRetentionService>());
			}).Build();
			Logs = (DataStoreTableLogService)Host.Services.GetRequiredService<IDataStoreTableLogService>();
			Retention = Host.Services.GetRequiredService<DataStoreRetentionService>();
			Tables.Setup(x => x.IsLocal(It.IsAny<TableType>())).Returns(true);
			Tables.Setup(x => x.GetLocalTableTypes()).Returns(Array.Empty<TableType>());
			Tables.Setup(x => x.RunGarbageCollectionAsync(It.IsAny<TableType>(), It.IsAny<KeyspaceId>(), It.IsAny<string>(), It.IsAny<CancellationToken>()))
				.Returns(async (TableType type, KeyspaceId keyspace, string prefix, CancellationToken token) =>
				{
					await Logs.GetLogFor(keyspace, type, prefix).RunGarbageCollectionAsync(token);
				});
		}

		public FilesystemDataStoreTableLog CreateReader(string prefix)
		{
			Mock<IOptionsMonitor<DataStoreSettings>> settings = new();
			settings.SetupGet(x => x.CurrentValue).Returns(new DataStoreSettings { RootDir = Path.Combine(_root, "reader") });
			return new FilesystemDataStoreTableLog(settings.Object, Host.Services.GetRequiredService<IOptionsMonitor<GCSettings>>(), Store,
				Host.Services.GetRequiredService<ILogger<FilesystemDataStoreTableLog>>(), new KeyspaceId("test"), TableType.Blob, prefix);
		}

		public async ValueTask DisposeAsync()
		{
			await Host.StopAsync();
			foreach (IDisposable log in Logs.GetAllLogs().Cast<IDisposable>())
			{
				log.Dispose();
			}
			if (Host is IAsyncDisposable disposable)
			{
				await disposable.DisposeAsync();
			}
			else
			{
				Host.Dispose();
			}
			Directory.Delete(_root, true);
		}
	}

	private sealed class TestObjectStore : IDataStoreObjectStore
	{
		public ConcurrentDictionary<string, (byte[] Data, DateTime Modified)> Files { get; } = new();
		public Func<CancellationToken, Task>? BeforeDelete { get; set; }
		public Func<FileInfo, Task>? BeforePut { get; set; }
		public Func<DataStoreFile, CancellationToken, Task>? BeforeYield { get; set; }
		public Action? AfterPut { get; set; }
		private int _uploads;
		public int Uploads => Volatile.Read(ref _uploads);

		public async Task PutFileAsync(KeyspaceId keyspace, FileInfo localPath, string remotePath, CancellationToken cancellationToken)
		{
			if (BeforePut != null)
			{
				await BeforePut(localPath);
			}
			Files[remotePath] = (await File.ReadAllBytesAsync(localPath.FullName, cancellationToken), DateTime.UtcNow);
			Interlocked.Increment(ref _uploads);
			AfterPut?.Invoke();
		}

		public async Task<bool> GetFileAsync(KeyspaceId keyspace, string remotePath, FileInfo localFile, CancellationToken token)
		{
			if (!Files.TryGetValue(remotePath, out (byte[] Data, DateTime Modified) file))
			{
				return false;
			}
			await File.WriteAllBytesAsync(localFile.FullName, file.Data, token);
			return true;
		}

		public async IAsyncEnumerable<DataStoreFile> EnumerateFilesAsync(KeyspaceId keyspace, string remotePath, [EnumeratorCancellation] CancellationToken cancellationToken)
		{
			await Task.CompletedTask;
			foreach (KeyValuePair<string, (byte[] Data, DateTime Modified)> file in Files)
			{
				cancellationToken.ThrowIfCancellationRequested();
				if (file.Key.StartsWith(remotePath, StringComparison.Ordinal))
				{
					DataStoreFile snapshot = new(Path.GetFileName(file.Key), file.Value.Data.Length, file.Value.Modified);
					if (BeforeYield != null)
					{
						await BeforeYield(snapshot, cancellationToken);
					}
					yield return snapshot;
				}
			}
		}

		public async Task DeleteFilesAsync(KeyspaceId keyspace, string remotePath, CancellationToken cancellationToken)
		{
			if (BeforeDelete != null)
			{
				await BeforeDelete(cancellationToken);
			}
			Files.TryRemove(remotePath, out _);
		}

		public async IAsyncEnumerable<(KeyspaceId keyspace, string prefix)> EnumeratePrefixesAsync(TableType typeName, [EnumeratorCancellation] CancellationToken cancellationToken)
		{
			await Task.CompletedTask;
			cancellationToken.ThrowIfCancellationRequested();
			yield break;
		}
	}
}
