// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Implementation;
using Jupiter.Tests.Unit;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;

namespace Jupiter.UnitTests
{
	[TestClass]
	public class BlobCleanupServiceTest
	{
		[TestMethod]
		[DataRow(FilesystemUsageTrackingMode.Observe, 1)]
		[DataRow(FilesystemUsageTrackingMode.Tracked, 1)]
		public async Task FilesystemMaintenanceRunsWithExistingCleanupPollingAsync(FilesystemUsageTrackingMode mode, int pollingCleanups)
		{
			await using FilesystemUsageTests.Fixture fixture = new FilesystemUsageTests.Fixture(mode);
			fixture.GcSettings.CleanOldBlobs = false;
			fixture.GcSettings.BlobCleanupServiceEnabled = false;
			Mock<IServiceProvider> provider = new Mock<IServiceProvider>();
			IOptionsMonitor<FilesystemSettings> fsOptions = Mock.Of<IOptionsMonitor<FilesystemSettings>>(monitor => monitor.CurrentValue == fixture.Settings);
			IOptionsMonitor<GCSettings> gcOptions = Mock.Of<IOptionsMonitor<GCSettings>>(monitor => monitor.CurrentValue == fixture.GcSettings);
			UnrealCloudDDCSettings storage = new UnrealCloudDDCSettings { StorageImplementations = new[] { "FileSystem" } };
			IOptionsMonitor<UnrealCloudDDCSettings> storageOptions = Mock.Of<IOptionsMonitor<UnrealCloudDDCSettings>>(monitor => monitor.CurrentValue == storage);
			provider.Setup(p => p.GetService(typeof(IOptionsMonitor<FilesystemSettings>))).Returns(fsOptions);
			provider.Setup(p => p.GetService(typeof(IOptionsMonitor<UnrealCloudDDCSettings>))).Returns(storageOptions);
			provider.Setup(p => p.GetService(typeof(FileSystemStore))).Returns(fixture.Store);
			await using BlobCleanupService service = new BlobCleanupService(provider.Object, gcOptions, NullLogger<BlobCleanupService>.Instance);
			Assert.AreEqual(1, service.State.BlobMaintainers.Count);
			Assert.AreEqual(pollingCleanups, service.State.BlobCleanups.Count);
			await service.StartAsync(CancellationToken.None);
			await service.StopAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10));
		}

		[TestMethod]
		public async Task MemoryOnlyStartupDoesNotValidateFilesystemSettingsAsync()
		{
			ServiceCollection services = new ServiceCollection();
			services.AddOptions<FilesystemSettings>().ValidateDataAnnotations();
			services.AddOptions<UnrealCloudDDCSettings>().Configure(settings => settings.StorageImplementations = new[] { "Memory" });
			services.AddOptions<GCSettings>().Configure(settings =>
			{
				settings.CleanOldBlobs = false;
				settings.BlobCleanupServiceEnabled = false;
			});
			await using ServiceProvider provider = services.BuildServiceProvider();
			Assert.ThrowsExactly<OptionsValidationException>(() => _ = provider.GetRequiredService<IOptionsMonitor<FilesystemSettings>>().CurrentValue);
			await using BlobCleanupService service = new BlobCleanupService(provider, provider.GetRequiredService<IOptionsMonitor<GCSettings>>(), NullLogger<BlobCleanupService>.Instance);
			await service.StartAsync(CancellationToken.None);
			Assert.AreEqual(0, service.State.BlobMaintainers.Count);
		}

		[TestMethod]
		[Timeout(60000)]
		public async Task MaintenanceRetriesAfterFailureAndStopsAsync()
		{
			GCSettings settings = new GCSettings { CleanOldBlobs = false, BlobCleanupServiceEnabled = false };
			IOptionsMonitor<GCSettings> options = Mock.Of<IOptionsMonitor<GCSettings>>(monitor => monitor.CurrentValue == settings);
			await using BlobCleanupService service = new BlobCleanupService(Mock.Of<IServiceProvider>(), options, NullLogger<BlobCleanupService>.Instance);
			TaskCompletionSource restarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int attempts = 0;
			Mock<IBlobCleanup> cleanup = new Mock<IBlobCleanup>();
			cleanup.Setup(store => store.RunMaintenanceAsync(It.IsAny<CancellationToken>())).Returns(async (CancellationToken token) =>
			{
				if (Interlocked.Increment(ref attempts) == 1)
				{
					throw new IOException("Injected maintenance failure");
				}
				restarted.TrySetResult();
				await Task.Delay(Timeout.InfiniteTimeSpan, token);
			});
			service.RegisterCleanup(cleanup.Object, runCleanup: false);
			await service.StartAsync(CancellationToken.None);
			try
			{
				await restarted.Task.WaitAsync(TimeSpan.FromSeconds(45));
				Assert.AreEqual(2, attempts);
			}
			finally
			{
				await service.StopAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10));
			}
		}

		[TestMethod]
		[Timeout(60000)]
		public async Task MaintenanceRunsWithoutEvictionAndJoinsOnStopAsync()
		{
			GCSettings settings = new GCSettings { CleanOldBlobs = false, BlobCleanupServiceEnabled = false };
			IOptionsMonitor<GCSettings> options = Mock.Of<IOptionsMonitor<GCSettings>>(monitor => monitor.CurrentValue == settings);
			await using BlobCleanupService service = new BlobCleanupService(Mock.Of<IServiceProvider>(), options, NullLogger<BlobCleanupService>.Instance);
			TaskCompletionSource started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource finished = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			Mock<IBlobCleanup> cleanup = new Mock<IBlobCleanup>();
			cleanup.Setup(store => store.RunMaintenanceAsync(It.IsAny<CancellationToken>())).Returns(async (CancellationToken token) =>
			{
				started.TrySetResult();
				try
				{
					await Task.Delay(Timeout.InfiniteTimeSpan, token);
				}
				finally
				{
					finished.TrySetResult();
				}
			});
			service.RegisterCleanup(cleanup.Object, runCleanup: false);
			await service.StartAsync(CancellationToken.None);
			try
			{
				await started.Task.WaitAsync(TimeSpan.FromSeconds(10));
				Assert.IsFalse(finished.Task.IsCompleted);
				Assert.AreEqual(0, service.State.BlobCleanups.Count);
			}
			finally
			{
				await service.StopAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10));
			}
			Assert.IsTrue(finished.Task.IsCompletedSuccessfully);
			cleanup.Verify(store => store.CleanupAsync(It.IsAny<CancellationToken>()), Times.Never);
		}

		[TestMethod]
		public async Task CleanupOnPollAsync()
		{
			GCSettings gcSettings = new GCSettings()
			{
				CleanOldBlobs = false
			};
			IOptionsMonitor<GCSettings> gcSettingsMon = Mock.Of<IOptionsMonitor<GCSettings>>(_ => _.CurrentValue == gcSettings);
			await using BlobCleanupService blobCleanupService = new BlobCleanupService(Mock.Of<IServiceProvider>(), gcSettingsMon, NullLogger<BlobCleanupService>.Instance);

			Mock<IBlobCleanup> store1 = new Mock<IBlobCleanup>();
			store1.Setup(cleanup => cleanup.ShouldRun()).Returns(true);
			Mock<IBlobCleanup> store2 = new Mock<IBlobCleanup>();
			store2.Setup(cleanup => cleanup.ShouldRun()).Returns(true);
			blobCleanupService.RegisterCleanup(store1.Object);
			blobCleanupService.RegisterCleanup(store2.Object);

			using CancellationTokenSource tokenSource = new CancellationTokenSource();
			await blobCleanupService.OnPollAsync(blobCleanupService.State, tokenSource.Token);

			store1.Verify(m => m.CleanupAsync(It.IsAny<CancellationToken>()), Times.Once);
			store2.Verify(m => m.CleanupAsync(It.IsAny<CancellationToken>()), Times.Once);
		}
	}
}
