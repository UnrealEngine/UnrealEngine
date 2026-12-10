// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;

namespace Jupiter.Implementation
{
	public interface IBlobCleanup
	{
		bool ShouldRun();
		Task<ulong> CleanupAsync(CancellationToken none);

		/// <summary>Optional continuous maintenance, independent of eviction polling.</summary>
		Task RunMaintenanceAsync(CancellationToken cancellationToken) => Task.CompletedTask;
	}

	public class BlobCleanupState
	{
		public List<IBlobCleanup> BlobCleanups { get; } = new List<IBlobCleanup>();
		public List<IBlobCleanup> BlobMaintainers { get; } = new List<IBlobCleanup>();
	}

	public class BlobCleanupService : PollingService<BlobCleanupState>
	{
		private readonly IOptionsMonitor<GCSettings> _settings;
		private volatile bool _alreadyPolling;
		private readonly ILogger _logger;
		private readonly List<Task> _maintenanceTasks = new List<Task>();

		protected override bool ShouldStartPolling()
		{
			return _settings.CurrentValue.BlobCleanupServiceEnabled;
		}

		public BlobCleanupService(IServiceProvider provider, IOptionsMonitor<GCSettings> settings, ILogger<BlobCleanupService> logger) : base(serviceName: nameof(BlobCleanupService), settings.CurrentValue.BlobCleanupPollFrequency, new BlobCleanupState(), logger)
		{
			_settings = settings;
			_logger = logger;

			if (settings.CurrentValue.CleanOldBlobs)
			{
				OrphanBlobCleanupRefs orphanBlobCleanupRefs = provider.GetService<OrphanBlobCleanupRefs>()!;
				RegisterCleanup(orphanBlobCleanupRefs);
			}

			bool trackFilesystem = provider.GetService<IOptionsMonitor<UnrealCloudDDCSettings>>()?.CurrentValue.GetStorageImplementations().Contains(UnrealCloudDDCSettings.StorageBackendImplementations.FileSystem) == true
				&& provider.GetService<IOptionsMonitor<FilesystemSettings>>()?.CurrentValue.UsageTracking.Mode is FilesystemUsageTrackingMode.Observe or FilesystemUsageTrackingMode.Tracked;
			if (settings.CurrentValue.RunFilesystemCleanup || trackFilesystem)
			{
				FileSystemStore? fileSystemStore = provider.GetService<FileSystemStore>();
				if (fileSystemStore != null)
				{
					RegisterCleanup(fileSystemStore, runCleanup: settings.CurrentValue.RunFilesystemCleanup);
				}
			}
		}

		public void RegisterCleanup(IBlobCleanup cleanup, bool runCleanup = true)
		{
			State.BlobMaintainers.Add(cleanup);
			if (runCleanup)
			{
				State.BlobCleanups.Add(cleanup);
			}
		}

		protected override Task OnStartingAsync(BlobCleanupState state)
		{
			foreach (IBlobCleanup cleanup in state.BlobMaintainers)
			{
				_maintenanceTasks.Add(Task.Run(() => RunMaintenanceAsync(cleanup, StoppingToken)));
			}
			return Task.CompletedTask;
		}

		private async Task RunMaintenanceAsync(IBlobCleanup cleanup, CancellationToken cancellationToken)
		{
			while (!cancellationToken.IsCancellationRequested)
			{
				try
				{
					await cleanup.RunMaintenanceAsync(cancellationToken);
					return;
				}
				catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
				{
					return;
				}
				catch (Exception ex)
				{
					_logger.LogError(ex, "Blob maintenance failed for {BlobCleanup}; retrying in 30 seconds", cleanup.GetType().Name);
				}
				try
				{
					await Task.Delay(TimeSpan.FromSeconds(30), cancellationToken);
				}
				catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
				{
					return;
				}
			}
		}

		protected override async Task OnStoppingAsync(BlobCleanupState state, CancellationToken cancellationToken)
		{
			// The polling lifetime token has already been cancelled. Join maintenance
			// before DI disposes any store, including when eviction polling was disabled.
			await Task.WhenAll(_maintenanceTasks);
			await base.OnStoppingAsync(state, cancellationToken);
		}

		public override async Task<bool> OnPollAsync(BlobCleanupState state, CancellationToken cancellationToken)
		{
			if (_alreadyPolling)
			{
				return false;
			}

			_alreadyPolling = true;
			try
			{
				await CleanupAsync(state, cancellationToken);
				return true;
			}
			finally
			{
				_alreadyPolling = false;
			}
		}

		public async Task CleanupAsync(BlobCleanupState state, CancellationToken cancellationToken)
		{
			foreach (IBlobCleanup blobCleanup in state.BlobCleanups)
			{
				if (!blobCleanup.ShouldRun())
				{
					continue;
				}

				string type = blobCleanup.GetType().ToString();
				_logger.LogInformation("Blob cleanup running for {BlobCleanup}", type);

				_logger.LogInformation("Attempting to run Blob Cleanup {BlobCleanup}. ", type);
				try
				{
					ulong countOfBlobsCleaned = await blobCleanup.CleanupAsync(cancellationToken);
					_logger.LogInformation("Ran blob cleanup {BlobCleanup}. Deleted {CountBlobRecords}", type, countOfBlobsCleaned);
				}
				catch (Exception e)
				{
					_logger.LogError(e, "Exception running Blob Cleanup {BlobCleanup} .", type);
				}
			}
		}
	}
}

