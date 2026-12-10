// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry.Trace;

namespace Jupiter.Tests.Unit
{
	[DoNotParallelize]
	[TestClass]
	public class DataStoreRefreshShutdownTests
	{
		private static TaskCompletionSource Signal() => new(TaskCreationOptions.RunContinuationsAsynchronously);

		[TestMethod]
		[DataRow(false, false, false, false)]
		[DataRow(true, false, false, false)]
		[DataRow(false, true, false, false)]
		[DataRow(false, false, true, false)]
		[DataRow(true, false, false, true)]
		public async Task LogShutdownDrainsBeforeEnumeratingAndFlushingLogsAsync(bool expireDuringDrain, bool expireDuringFlush, bool failFirstFlush, bool finishAfterDeadline)
		{
			using CancellationTokenSource deadline = new();
			int expectedUploads = expireDuringDrain || expireDuringFlush || failFirstFlush ? 2 : 1;
			string root = Directory.CreateTempSubdirectory("datastore-refresh-shutdown-").FullName;
			try
			{
				int uploads = 0;
				Mock<IDataStoreObjectStore> store = new();
				store.Setup(x => x.PutFileAsync(It.IsAny<KeyspaceId>(), It.IsAny<FileInfo>(), It.IsAny<string>(), It.IsAny<CancellationToken>()))
					.Returns(async () =>
					{
						int count = Interlocked.Increment(ref uploads);
						if (expireDuringFlush && count == 1)
						{
							await deadline.CancelAsync();
						}
						if (failFirstFlush && count == 1)
						{
							throw new IOException("failed upload");
						}
					});
				ServiceCollection services = new();
				services.AddLogging();
				services.Configure<DataStoreSettings>(settings =>
				{
					settings.Enabled = true;
					settings.RootDir = root;
				});
				services.Configure<UnrealCloudDDCSettings>(settings => settings.DataStoreImplementation = UnrealCloudDDCSettings.DataStoreImplementations.Filesystem);
				services.Configure<GCSettings>(_ => { });
				services.AddSingleton(store.Object);
				services.AddSingleton(Mock.Of<ICloudEventSource>());
				services.AddSingleton(TracerProvider.Default.GetTracer("refresh-shutdown-tests"));
				services.AddSingleton<DataStoreRefreshService>();
				services.AddSingleton<DataStoreTableLogService>();
				services.AddSingleton(Mock.Of<IDataStoreTableService>());
				await using ServiceProvider provider = services.BuildServiceProvider();
				DataStoreRefreshService refreshes = provider.GetRequiredService<DataStoreRefreshService>();
				DataStoreTableLogService logs = provider.GetRequiredService<DataStoreTableLogService>();
				try
				{
					await refreshes.StartAsync(default);
					TaskCompletionSource entered = Signal(), release = Signal();
					async Task AppendAsync(CancellationToken token)
					{
						for (int i = 0; i < expectedUploads; i++)
						{
							IDataStoreTableLog log = logs.GetLogFor(new KeyspaceId("test"), TableType.Blob, i.ToString(System.Globalization.CultureInfo.InvariantCulture));
							await log.InsertAsync(new DataStorePartitionKey(new byte[20]), new byte[] { 1 }, token);
						}
					}
					// Normally the log is created by the pending callback after drain starts. In the timeout
					// case, cover both existing open segments and a callback that creates logs after cancellation.
					using TestWork work = new(async token =>
					{
						if (expireDuringDrain && !finishAfterDeadline)
						{
							await AppendAsync(token);
						}
						entered.SetResult();
						if (finishAfterDeadline)
						{
							await release.Task;
						}
						else
						{
							await release.Task.WaitAsync(token);
						}
						if (!expireDuringDrain || finishAfterDeadline)
						{
							await AppendAsync(CancellationToken.None);
						}
					});
					Assert.IsTrue(refreshes.TryEnqueue(work));
					await entered.Task.WaitAsync(TimeSpan.FromSeconds(10));
					// With an expired token and no logs yet, an unjoined drain would complete the hook
					// synchronously. It must instead wait for this callback's late appends before flushing.
					if (finishAfterDeadline)
					{
						await deadline.CancelAsync();
					}
					Task stop = logs.StopAsync(deadline.Token);
					try
					{
						Assert.IsFalse(stop.IsCompleted);
						Assert.AreEqual(0, uploads);
						if (expireDuringDrain)
						{
							await deadline.CancelAsync();
						}
					}
					finally
					{
						if (!expireDuringDrain || finishAfterDeadline)
						{
							release.TrySetResult();
					}
					}
					if (failFirstFlush)
					{
						await Assert.ThrowsAsync<AggregateException>(() => stop.WaitAsync(TimeSpan.FromSeconds(10)));
					}
					else
					{
						await stop.WaitAsync(TimeSpan.FromSeconds(10));
					}
					Assert.AreEqual(expectedUploads, uploads);
					await refreshes.IdleTask.WaitAsync(TimeSpan.FromSeconds(10));
					Assert.AreEqual(0, refreshes.PendingCount);
					if (failFirstFlush)
					{
						await Assert.ThrowsAsync<AggregateException>(() => logs.StopAsync(default));
					}
					else
					{
						await logs.StopAsync(default);
					}
					Assert.AreEqual(expectedUploads, uploads, "repeated stop must not flush again");
				}
				finally
				{
					foreach (IDataStoreTableLog log in logs.GetAllLogs())
					{
						((IDisposable)log).Dispose();
					}
				}
			}
			finally
			{
				Directory.Delete(root, recursive: true);
			}
		}

		[TestMethod]
		public async Task ShutdownDeadlineCancelsOwnedWorkAndReleasesReservationsAsync()
		{
			Mock<IOptionsMonitor<DataStoreSettings>> options = new();
			options.SetupGet(x => x.CurrentValue).Returns(new DataStoreSettings());
			await using DataStoreRefreshService refreshes = new(options.Object, NullLogger<DataStoreRefreshService>.Instance);
			TaskCompletionSource entered = Signal();
			using TestWork work = new(async token =>
			{
				entered.SetResult();
				await Task.Delay(Timeout.InfiniteTimeSpan, token);
			});
			Assert.IsTrue(refreshes.TryEnqueue(work));
			await refreshes.StartAsync(default);
			await entered.Task.WaitAsync(TimeSpan.FromSeconds(10));
			using CancellationTokenSource deadline = new();
			Task stop = refreshes.StopAsync(deadline.Token);
			await deadline.CancelAsync();
			await Assert.ThrowsAsync<OperationCanceledException>(() => stop);
			await refreshes.DisposeAsync();
			Assert.AreEqual(0, refreshes.PendingCount);
			Assert.IsTrue(work.Disposed);
		}

		[TestMethod]
		public async Task ExpiredDrainJoinsExecutingCallbackAndSkipsQueuedWorkAsync()
		{
			Mock<IOptionsMonitor<DataStoreSettings>> options = new();
			options.SetupGet(x => x.CurrentValue).Returns(new DataStoreSettings { BackgroundRefreshConcurrency = 1 });
			await using DataStoreRefreshService refreshes = new(options.Object, NullLogger<DataStoreRefreshService>.Instance);
			TaskCompletionSource entered = Signal(), release = Signal();
			using TestWork executing = new(async _ =>
			{
				entered.SetResult();
				await release.Task;
			});
			bool queuedExecuted = false;
			using TestWork queued = new(_ =>
			{
				queuedExecuted = true;
				return Task.CompletedTask;
			});
			Assert.IsTrue(refreshes.TryEnqueue(executing));
			await refreshes.StartAsync(default);
			await entered.Task.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.IsTrue(refreshes.TryEnqueue(queued));
			using CancellationTokenSource expired = new();
			await expired.CancelAsync();
			Task drain = refreshes.DrainAsync(expired.Token);
			try
			{
				Assert.IsFalse(drain.IsCompleted, "cancellation must not detach the executing callback");
				Assert.IsFalse(executing.Disposed);
			}
			finally
			{
				release.TrySetResult();
			}
			await Assert.ThrowsAsync<OperationCanceledException>(() => drain.WaitAsync(TimeSpan.FromSeconds(10)));
			Assert.IsTrue(executing.Disposed);
			Assert.IsTrue(queued.Disposed);
			Assert.IsFalse(queuedExecuted);
			Assert.AreEqual(0, refreshes.PendingCount);
		}

		[TestMethod]
		public async Task DrainStartsWorkersForPreviouslyQueuedWorkAsync()
		{
			Mock<IOptionsMonitor<DataStoreSettings>> options = new();
			options.SetupGet(x => x.CurrentValue).Returns(new DataStoreSettings());
			await using DataStoreRefreshService refreshes = new(options.Object, NullLogger<DataStoreRefreshService>.Instance);
			bool executed = false;
			using TestWork work = new(_ =>
			{
				executed = true;
				return Task.CompletedTask;
			});
			Assert.IsTrue(refreshes.TryEnqueue(work));

			await refreshes.DrainAsync(default).WaitAsync(TimeSpan.FromSeconds(10));

			Assert.IsTrue(executed);
			Assert.IsTrue(work.Disposed);
			Assert.AreEqual(0, refreshes.PendingCount);
		}

		[TestMethod]
		public async Task PollingStopsAndJoinsBeforeFinalHookAsync()
		{
			await using TestPollingService service = new();
			await service.StartAsync(default);
			await service.Entered.Task.WaitAsync(TimeSpan.FromSeconds(10));
			await service.StopAsync(default).WaitAsync(TimeSpan.FromSeconds(10));
			Assert.IsTrue(service.JoinedBeforeHook);
			await service.StopAsync(default);
			Assert.AreEqual(1, service.Hooks);
		}

		[TestMethod]
		public async Task ExpiredDeadlineStillJoinsPollAndRunsHookAsync()
		{
			await using TestPollingService service = new() { HoldAfterCancellation = true };
			await service.StartAsync(default);
			await service.Entered.Task.WaitAsync(TimeSpan.FromSeconds(10));
			using CancellationTokenSource expired = new();
			await expired.CancelAsync();
			Task stop = service.StopAsync(expired.Token);
			Assert.IsFalse(stop.IsCompleted);
			Assert.AreEqual(0, service.Hooks);
			service.Release.SetResult();
			await stop.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.IsTrue(service.JoinedBeforeHook);
			Assert.AreEqual(1, service.Hooks);
		}

		[TestMethod]
		public async Task CancelledHookDoesNotReplayCancellationOnDisposeAsync()
		{
			await using TestPollingService service = new() { CancelHook = true };
			await Assert.ThrowsAsync<OperationCanceledException>(() => service.StopAsync(default));
			await service.DisposeAsync();
			Assert.AreEqual(1, service.Hooks);
		}

		private sealed class TestWork : IDataStoreRefreshWork
		{
			private readonly Func<CancellationToken, Task> _execute;
			public TestWork(Func<CancellationToken, Task> execute) => _execute = execute;
			public TableType Type => TableType.Blob;
			public bool Disposed { get; private set; }
			public Task ExecuteAsync(CancellationToken cancellationToken) => _execute(cancellationToken);
			public void Dispose() => Disposed = true;
		}

		private sealed class TestPollingService : PollingService<object>
		{
			public TaskCompletionSource Entered { get; } = Signal();
			public TaskCompletionSource Release { get; } = Signal();
			public bool HoldAfterCancellation { get; set; }
			public bool CancelHook { get; set; }
			public bool JoinedBeforeHook { get; private set; }
			public int Hooks { get; private set; }
			private bool _exited;
			public TestPollingService() : base("test", TimeSpan.FromHours(1), new object(), NullLogger.Instance) { }
			public override async Task<bool> OnPollAsync(object state, CancellationToken cancellationToken)
			{
				Entered.SetResult();
				try
				{
					await Task.Delay(Timeout.InfiniteTimeSpan, cancellationToken);
				}
				finally
				{
					if (HoldAfterCancellation)
					{
						await Release.Task;
					}
					_exited = true;
				}
				return true;
			}
			protected override Task OnStoppingAsync(object state, CancellationToken cancellationToken)
			{
				Hooks++;
				JoinedBeforeHook = _exited;
				if (CancelHook)
				{
					throw new OperationCanceledException(cancellationToken);
				}
				return Task.CompletedTask;
			}
		}
	}
}
