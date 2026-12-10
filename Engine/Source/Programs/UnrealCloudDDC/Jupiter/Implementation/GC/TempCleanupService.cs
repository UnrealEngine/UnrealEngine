// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common.Implementation;
using Jupiter.DataStore;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;

namespace Jupiter.Implementation
{
	public class TempCleanupService : PollingService<object>
	{
		private readonly IOptionsMonitor<GCSettings> _gcSettings;
		private readonly IOptionsMonitor<BufferedPayloadOptions> _bufferedPayloadOptions;
		private volatile bool _alreadyPolling;
		private readonly ILogger _logger;

		public TempCleanupService(IOptionsMonitor<GCSettings> gcSettings, IOptionsMonitor<BufferedPayloadOptions> bufferedPayloadOptions, ILogger<TempCleanupService> logger) : base(serviceName: nameof(TempCleanupService), gcSettings.CurrentValue.TempCleanupPollFrequency, new object(), logger)
		{
			_gcSettings = gcSettings;
			_bufferedPayloadOptions = bufferedPayloadOptions;
			_logger = logger;
		}

		protected override bool ShouldStartPolling()
		{
			return _gcSettings.CurrentValue.CleanTempFiles;
		}

		public override async Task<bool> OnPollAsync(object state, CancellationToken cancellationToken)
		{
			if (_alreadyPolling)
			{
				return false;
			}

			_alreadyPolling = true;
			try
			{
				await Task.Run(() => Cleanup(cancellationToken), cancellationToken);
				return true;
			}
			catch (Exception ex)
			{
				_logger.LogError(ex, "Exception running temp file cleanup");
				return false;
			}
			finally
			{
				_alreadyPolling = false;
			}
		}

		private void Cleanup(CancellationToken cancellationToken)
		{
			_logger.LogInformation("Beginning temp file cleanup");
			
			IEnumerable<FileInfo> fileInfos = GetObjectsOlderThan(DateTime.Now - _gcSettings.CurrentValue.TempCleanupMaximumAge);

			ulong countOfBlobsRemoved = 0;
			string spoolDirectory = PartitionReplaySpool.GetDirectory(_bufferedPayloadOptions.CurrentValue.FilesystemTempPayloadRoot);
			
			foreach (FileInfo fi in fileInfos)
			{
				if (cancellationToken.IsCancellationRequested)
				{
					break;
				}
				
				try
				{
					if (String.Equals(fi.DirectoryName, spoolDirectory,
						OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal))
					{
						// Spools can outlive the age cutoff. An exclusive open fails while any rebuild process owns
						// the file; DeleteOnClose removes only abandoned spools while we still own that exclusive handle.
						try
						{
							using FileStream abandoned = new FileStream(fi.FullName, FileMode.Open, FileAccess.ReadWrite, FileShare.None, 1, FileOptions.DeleteOnClose);
						}
						catch (UnauthorizedAccessException ex)
						{
							_logger.LogWarning(ex, "Unable to remove abandoned replay spool {SpoolPath}", fi.FullName);
							continue;
						}
						countOfBlobsRemoved++;
						continue;
					}
					fi.Delete();
					countOfBlobsRemoved++;
				}
				catch (FileNotFoundException)
				{
					// Already deleted
				}
				catch (DirectoryNotFoundException)
				{
					// Already deleted
				}
				catch (IOException)
				{
					// in use
				}
			}
			
			_logger.LogInformation("Removed {Count} temp files", countOfBlobsRemoved);
		}

		private IEnumerable<FileInfo> GetObjectsOlderThan(DateTime cutoff)
		{
			DirectoryInfo di = new DirectoryInfo(_bufferedPayloadOptions.CurrentValue.FilesystemTempPayloadRoot);
			
			if (!di.Exists)
			{
				return Array.Empty<FileInfo>();
			}
			
			return di.EnumerateFiles("*", SearchOption.AllDirectories).Where(x => x.LastWriteTime < cutoff);
		}
	}
}

