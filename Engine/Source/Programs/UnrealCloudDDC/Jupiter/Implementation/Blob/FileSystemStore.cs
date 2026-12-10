// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Jupiter.Common;
using Jupiter.Common.Implementation;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;
using OpenTelemetry.Trace;

namespace Jupiter.Implementation
{
	public class FileSystemStore : IBlobStore, IBlobCleanup, IDisposable
	{
		private readonly IServiceProvider _provider;
		private readonly FilesystemUsageTracker _usageTracker;
		private readonly INamespacePolicyResolver _namespacePolicyResolver;
		private readonly IOptionsMonitor<FilesystemSettings> _settings;
		private readonly TimeProvider _timeProvider;
		private readonly SemaphoreSlim _usageInitializationGate = new SemaphoreSlim(1);
		private readonly Tracer _tracer;
		private readonly ILogger<FileSystemStore> _logger;
		private readonly string _rootDir;
		private readonly string _usageMetadataPath;
		private readonly string _usageMetadataPrefix;
		private readonly object[] _mutationGates = new object[256];
		private readonly ConcurrentDictionary<NamespaceId, Lazy<FileStorageBackend>> _backends = new ConcurrentDictionary<NamespaceId, Lazy<FileStorageBackend>>();

		public FileSystemStore(IOptionsMonitor<FilesystemSettings> settings, Tracer tracer, ILogger<FileSystemStore> logger, IServiceProvider provider, INamespacePolicyResolver namespacePolicyResolver, FilesystemUsageTracker usageTracker, TimeProvider? timeProvider = null)
		{
			_settings = settings;
			_timeProvider = timeProvider ?? TimeProvider.System;
			ValidateUsageSettings(settings.CurrentValue.UsageTracking);
			_rootDir = Path.GetFullPath(PathUtil.ResolvePath(settings.CurrentValue.RootDir));
			_usageMetadataPath = Path.Combine(_rootDir, UsageDirectoryName);
			_usageMetadataPrefix = _usageMetadataPath + Path.DirectorySeparatorChar;
			for (int index = 0; index < _mutationGates.Length; index++)
			{
				_mutationGates[index] = new object();
			}
			_tracer = tracer;
			_logger = logger;
			_provider = provider;
			_usageTracker = usageTracker;
			_namespacePolicyResolver = namespacePolicyResolver;
		}

		private static void ValidateUsageSettings(FilesystemUsageTrackingSettings settings)
		{
			if (settings.MaxReconciliationAge <= TimeSpan.Zero || settings.MaxRestoredCheckpointAge <= TimeSpan.Zero)
			{
				throw new ArgumentOutOfRangeException(nameof(settings), "Filesystem usage age limits must be positive.");
			}
		}

		internal FileStorageBackend GetBackend(NamespaceId ns)
		{
			return _backends.GetOrAdd(ns, x => new Lazy<FileStorageBackend>(() => new FileStorageBackend(GetFilesystemPath(x), x, _provider.GetRequiredService<ILogger<FileStorageBackend>>(), _usageTracker, _mutationGates))).Value;
		}

		public void Dispose()
		{
			Dispose(true);
			GC.SuppressFinalize(this);
		}

		protected virtual void Dispose(bool disposing)
		{
			if (disposing)
			{
				_usageInitializationGate.Dispose();
				foreach (Lazy<FileStorageBackend> backend in _backends.Values)
				{
					if (backend.IsValueCreated)
					{
						backend.Value.Dispose();
					}
				}
			}
		}

		private string GetRootDir()
		{
			return _rootDir;
		}

		public static string GetFilesystemPath(BlobId blob)
		{
			const int CountOfCharactersPerDirectory = 2;
			string objectName = blob.ToString();
			string firstPart = objectName.Substring(0, CountOfCharactersPerDirectory);
			string secondPart = objectName.Substring(CountOfCharactersPerDirectory, CountOfCharactersPerDirectory);
			string fileName = objectName;

			return Path.Combine(firstPart, secondPart, fileName);
		}

		public static FileInfo GetFilesystemPath(string rootDir, NamespaceId ns, BlobId blob)
		{
			return new FileInfo(Path.Combine(rootDir, ns.ToString(), GetFilesystemPath(blob)));
		}

		public DirectoryReference GetFilesystemPath(NamespaceId ns)
		{
			return DirectoryReference.Combine(new DirectoryReference(GetRootDir()), ns.ToString());
		}

		public Task<Uri?> GetObjectByRedirectAsync(NamespaceId ns, BlobId identifier, CancellationToken cancellationToken = default)
		{
			// not supported
			return Task.FromResult<Uri?>(null);
		}

		public Task<BlobMetadata> GetObjectMetadataAsync(NamespaceId ns, BlobId blobId, CancellationToken cancellationToken = default)
		{
			try
			{
				string path = GetFilesystemPath(blobId);
				return GetBackend(ns).GetMetadata(path);
			}
			catch (FileNotFoundException)
			{
				throw new BlobNotFoundException(ns, blobId);
			}
		}

		public Task<ulong> CopyBlobAsync(NamespaceId ns, NamespaceId targetNamespace, BlobId blobId, CancellationToken cancellationToken = default)
		{
			throw new NotImplementedException();
		}

		public Task<Uri?> PutObjectWithRedirectAsync(NamespaceId ns, BlobId identifier, CancellationToken cancellationToken = default)
		{
			// not supported
			return Task.FromResult<Uri?>(null);
		}
		public async Task<BlobId> PutObjectAsync(NamespaceId ns, ReadOnlyMemory<byte> content, BlobId blobIdentifier, CancellationToken cancellationToken = default)
		{
			using EpicGames.Core.ReadOnlyMemoryStream stream = new EpicGames.Core.ReadOnlyMemoryStream(content);
			return await PutObjectAsync(ns, stream, blobIdentifier, cancellationToken);
		}

		public async Task<BlobId> PutObjectAsync(NamespaceId ns, Stream content, BlobId blobIdentifier, CancellationToken cancellationToken = default)
		{
			string path = GetFilesystemPath(blobIdentifier);
			await GetBackend(ns).WriteAsync(path, content, cancellationToken);
			return blobIdentifier;
		}

		public async Task<BlobId> PutObjectAsync(NamespaceId ns, byte[] content, BlobId blobIdentifier, CancellationToken cancellationToken = default)
		{
			using MemoryStream stream = new MemoryStream(content);
			return await PutObjectAsync(ns, stream, blobIdentifier, cancellationToken);
		}

		public async Task<BlobContents> GetObjectAsync(NamespaceId ns, BlobId blob, LastAccessTrackingFlags flags, bool supportsRedirectUri = false, CancellationToken cancellationToken = default)
		{
			string path = GetFilesystemPath(blob);

			BlobContents? contents = await GetBackend(ns).TryReadAsync(path, flags, cancellationToken);
			if (contents == null)
			{
				throw new BlobNotFoundException(ns, blob);
			}

			return contents;
		}

		public async Task<bool> ExistsAsync(NamespaceId ns, BlobId blob, bool forceCheck, CancellationToken cancellationToken = default)
		{
			string path = GetFilesystemPath(blob);
			return await GetBackend(ns).ExistsAsync(path, cancellationToken);
		}

		public async Task DeleteObjectAsync(NamespaceId ns, BlobId objectName, CancellationToken cancellationToken = default)
		{
			string path = GetFilesystemPath(objectName);
			await GetBackend(ns).DeleteAsync(path, cancellationToken);
		}

		public async Task DeleteObjectAsync(IEnumerable<NamespaceId> namespaces, BlobId objectName, CancellationToken cancellationToken = default)
		{
			string path = GetFilesystemPath(objectName);
			foreach (NamespaceId ns in namespaces)
			{
				await GetBackend(ns).DeleteAsync(path, cancellationToken);
			}
		}
		
		public Task DeleteNamespaceAsync(NamespaceId ns, CancellationToken cancellationToken = default)
		{
			GetBackend(ns).DeleteNamespace(() =>
			{
				DirectoryInfo directory = GetFilesystemPath(ns).ToDirectoryInfo();
				if (directory.Exists)
				{
					directory.Delete(true);
				}
			}, cancellationToken);
			return Task.CompletedTask;
		}

		public async IAsyncEnumerable<(BlobId, DateTime)> ListObjectsAsync(NamespaceId ns, [EnumeratorCancellation] CancellationToken cancellationToken = default)
		{
			IStorageBackend backend = GetBackend(ns);
			await foreach ((string path, DateTime time) in backend.ListAsync(cancellationToken))
			{
				string name = path.Substring(path.LastIndexOf('/') + 1);
				if (!BlobId.TryParse(name, out BlobId? blobId))
				{
					// ignore malformed hashes
					continue;
				}

				yield return (blobId!, time);
			}
		}

		public bool ShouldRun()
		{
			return true;
		}

		public async Task<ulong> CleanupAsync(CancellationToken cancellationToken = default)
		{
			return await CleanupInternalAsync(cancellationToken);
		}

		/// <summary>
		/// Clean the store from expired files
		/// 
		/// Uses the configuration to remove the least recently accessed (modified) blobs
		/// </summary>
		/// <param name="cancellationToken">Cancellation token</param>
		/// <returns></returns>
		public async Task<ulong> CleanupInternalAsync(CancellationToken cancellationToken = default)
		{
			using TelemetrySpan scope = _tracer.StartActiveSpan("gc.filesystem")
				.SetAttribute("operation.name", "gc.filesystem");

			bool perNamespaceGC = _settings.CurrentValue.PerNamespaceGC;
			ulong countOfBlobsRemoved = 0;

			if (perNamespaceGC)
			{
				ParallelOptions options = new ParallelOptions
				{
					MaxDegreeOfParallelism = _settings.CurrentValue.MaxParallelCleanups,
					CancellationToken = cancellationToken
				};
				// Run each namespace on a worker because estimated sizing and filesystem deletion can complete synchronously.
				await Parallel.ForEachAsync(ListNamespaces().Distinct(), options, async (ns, _) =>
				{
					// A sibling failure must not cancel cleanup already running in another namespace.
					ulong removed = await RunGCAsync(ns, cancellationToken);
					Interlocked.Add(ref countOfBlobsRemoved, removed);
				});
			}
			else
			{
				// legacy global GC
				countOfBlobsRemoved += await RunGCAsync(ns: null, cancellationToken);
			}

			return countOfBlobsRemoved;
		}

		private bool IsRecent(long ticks, TimeSpan maximumAge)
		{
			long now = _timeProvider.GetUtcNow().Ticks;
			return ticks > 0 && ticks <= now && now - ticks <= maximumAge.Ticks;
		}

		internal bool IsUsageEligible(FilesystemUsageTracker.UsageReport report)
		{
			FilesystemUsageTrackingSettings settings = _settings.CurrentValue.UsageTracking;
			ValidateUsageSettings(settings);
			return report.MeasuredLeaves == FilesystemUsageTracker.LeafCount && report.EstimatedBytes >= 0
				&& IsRecent(report.LastReconciliationTicks, settings.MaxReconciliationAge);
		}

		private async Task<ulong> RunGCAsync(NamespaceId? ns, CancellationToken cancellationToken = default)
		{
			ulong countOfBlobsRemoved = 0;
			HashSet<string> failedDeletes = new HashSet<string>(StringComparer.Ordinal);
			(long triggerSize, long targetSize) = GetTriggerAndTargetSize(ns);

			// Perform a maximum of 5 clean up runs
			for (int i = 0; i < 5; i++)
			{
				(long size, string usageSource) = await MeasureDiskSpaceUsageAsync(ns, forceScan: false);
				// Keep the existing message templates so dashboard queries continue to match.
				using IDisposable? usageScope = _logger.BeginScope(new Dictionary<string, object>
				{
					["UsageSource"] = usageSource
				});
				string nsString = ns != null ? ns.ToString()! : "All";
				// first check to see if we should trigger at all, this happens for each run but only really matters for the first attempt
				if (size < triggerSize)
				{
					_logger.LogInformation("Filesystem cleanup not running. Disksize used: '{UsedDiskSize}'. Namespace: '{Namespace}'. Trigger size was {TriggerSize}", size, nsString, triggerSize);
					return countOfBlobsRemoved;
				}

				// then check if we have reached the target size, if not we should continue running
				if (size <= targetSize)
				{
					_logger.LogInformation("Filesystem cleanup reached target size. Disksize used: '{UsedDiskSize}'. Namespace: '{Namespace}'. Target size was {TargetSize}", size, nsString, targetSize);

					return countOfBlobsRemoved;
				}

				_logger.LogInformation("Filesystem cleanup running. Disksize used: '{UsedDiskSize}'.Namespace: '{Namespace}'. Trigger size was {TriggerSize}", size, nsString, triggerSize);

				// define progressively shorter windows of how long we keep data around for, based on their last write time
				DateTime[] cutoffPeriods = new DateTime[]
				{
					DateTime.Now.AddDays(-14),
					DateTime.Now.AddDays(-7),
					DateTime.Now.AddDays(-3),
					DateTime.Now.AddDays(-1),
					DateTime.Now.AddHours(-12),
					DateTime.Now /* This is a bit extreme as it will just throw out any object that exists right now, but if we get this far we need to really remove something */
				};

				bool hadFiles = false;
				long totalBytesDeleted = 0;

				foreach (DateTime cutoff in cutoffPeriods)
				{
					long scanStart = Stopwatch.GetTimestamp();
					ulong removedBeforeScan = countOfBlobsRemoved;
					long bytesBeforeScan = totalBytesDeleted;
					CleanupScanStatistics statistics = new CleanupScanStatistics();
					_logger.LogInformation("Filesystem cleanup scanning. Namespace: '{Namespace}'. Cutoff: {Cutoff}", nsString, cutoff);
					try
					{
						IEnumerable<FileInfo> fileInfos = GetObjectsOlderThen(cutoff, ns, statistics, cancellationToken);

						foreach (FileInfo fi in fileInfos)
						{
							cancellationToken.ThrowIfCancellationRequested();
							if (failedDeletes.Contains(fi.FullName) || FileStorageBackend.IsTemporaryFileActive(fi.FullName))
							{
								continue;
							}
							hadFiles = true;
							try
							{
								long? removedBytes;
								if (IsCommittedBlob(fi))
								{
									NamespaceId candidateNamespace = ns ?? new NamespaceId(fi.Directory!.Parent!.Parent!.Name);
									string relativePath = Path.GetRelativePath(GetFilesystemPath(candidateNamespace).FullName, fi.FullName);
									removedBytes = GetBackend(candidateNamespace).DeleteIfOlder(relativePath, cutoff, cancellationToken);
								}
								else
								{
									// Legacy quota cleanup also reclaims abandoned uploads inside the cache.
									// They consume space but must not change committed-blob accounting.
									fi.Refresh();
									if (!fi.Exists || fi.LastWriteTime >= cutoff)
									{
										continue;
									}
									long length = fi.Length;
									fi.Delete();
									removedBytes = length;
								}
								if (removedBytes == null)
								{
									continue;
								}
								totalBytesDeleted += removedBytes.Value;
								++countOfBlobsRemoved;
								if (countOfBlobsRemoved == removedBeforeScan + 1)
								{
									_logger.LogInformation("Filesystem cleanup first deletion. Namespace: '{Namespace}'. Cutoff: {Cutoff}. Files scanned: {FilesScanned}. Time to first deletion: {FirstDeletionSeconds} seconds", nsString, cutoff, statistics.FilesScanned, Stopwatch.GetElapsedTime(scanStart).TotalSeconds);
								}

								long currentSize = size - totalBytesDeleted;
								if (currentSize <= targetSize || cancellationToken.IsCancellationRequested)
								{
									return countOfBlobsRemoved;
								}
							}
							catch (FileNotFoundException)
							{
								// if the file was gced while running we can just ignore it
							}
							catch (DirectoryNotFoundException)
							{
								// Namespace deletion can invalidate an enumerated candidate.
							}
							catch (IOException)
							{
								// Active readers may prevent unlinking on Windows. Retry on a later sweep.
								failedDeletes.Add(fi.FullName);
							}
						}
					}
					finally
					{
						_logger.LogInformation("Filesystem cleanup scan finished. Namespace: '{Namespace}'. Cutoff: {Cutoff}. Files scanned: {FilesScanned}. Files deleted: {FilesDeleted}. Bytes deleted: {BytesDeleted}. Duration: {ScanSeconds} seconds", nsString, cutoff, statistics.FilesScanned, countOfBlobsRemoved - removedBeforeScan, totalBytesDeleted - bytesBeforeScan, Stopwatch.GetElapsedTime(scanStart).TotalSeconds);
					}
				}

				if (!hadFiles || totalBytesDeleted == 0)
				{
					return countOfBlobsRemoved;
				}
			}

			return countOfBlobsRemoved;
		}

		private (long triggerSize, long targetSize) GetTriggerAndTargetSize(NamespaceId? ns)
		{
			if (ns == null)
			{
				ulong maxSizeBytes = _settings.CurrentValue.MaxSizeBytes;
				long triggerSize = (long)(maxSizeBytes * _settings.CurrentValue.TriggerThresholdPercentage);
				long targetSize = (long)(maxSizeBytes * _settings.CurrentValue.TargetThresholdPercentage); // Target to shrink to if triggered

				return (triggerSize, targetSize);
			}
			else
			{
				NamespacePolicy policy = _namespacePolicyResolver.GetPoliciesForNs(ns.Value);

				ulong? maxSizeBytesPerNs = policy.MaxFilesystemStorageBytes;
				ulong maxSizeBytes = maxSizeBytesPerNs ?? _settings.CurrentValue.MaxSizeBytes;

				long triggerSize = (long)(maxSizeBytes * _settings.CurrentValue.TriggerThresholdPercentage);
				long targetSize = (long)(maxSizeBytes * _settings.CurrentValue.TargetThresholdPercentage); // Target to shrink to if triggered
				return (triggerSize, targetSize);
			}
		}

		public IEnumerable<FileInfo> GetObjectsOlderThen(DateTime cutoff, NamespaceId? ns = null, CancellationToken cancellationToken = default)
		{
			return GetObjectsOlderThen(cutoff, ns, statistics: null, cancellationToken);
		}

		private sealed class CleanupScanStatistics
		{
			public long FilesScanned { get; set; }
		}

		private IEnumerable<FileInfo> GetObjectsOlderThen(DateTime cutoff, NamespaceId? ns, CleanupScanStatistics? statistics, CancellationToken cancellationToken)
		{
			string path = ns != null ? Path.Combine(GetRootDir(), ns.ToString()!) : GetRootDir();
			foreach (FileInfo file in EnumerateCleanupFiles(new DirectoryInfo(path), cancellationToken))
			{
				if (statistics != null)
				{
					statistics.FilesScanned++;
				}
				if (file.LastWriteTime < cutoff)
				{
					yield return file;
				}
			}
		}

		private IEnumerable<FileInfo> EnumerateCleanupFiles(DirectoryInfo directory, CancellationToken cancellationToken)
		{
			cancellationToken.ThrowIfCancellationRequested();
			StringComparison comparison = OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal;
			if (directory.FullName.Equals(_usageMetadataPath, comparison) || directory.FullName.StartsWith(_usageMetadataPrefix, comparison))
			{
				yield break;
			}

			IEnumerator<FileSystemInfo> entries;
			try
			{
				entries = directory.EnumerateFileSystemInfos("*", SearchOption.TopDirectoryOnly).GetEnumerator();
			}
			catch (DirectoryNotFoundException)
			{
				// A namespace or prefix can disappear between discovery and enumeration.
				yield break;
			}

			List<DirectoryInfo>? directories = null;
			using (entries)
			{
				while (MoveNextCleanupEntry(entries, cancellationToken))
				{
					if (entries.Current is DirectoryInfo child)
					{
						(directories ??= new List<DirectoryInfo>()).Add(child);
					}
					else if (entries.Current is FileInfo file && !IsUsageIdentity(file))
					{
						yield return file;
					}
				}
			}

			if (directories == null)
			{
				yield break;
			}

			// Only buffer immediate child directories (normally 256 hash prefixes), never files.
			// Visit each child depth first so an early stop need not discover the entire tree.
			for (int index = directories.Count - 1; index > 0; index--)
			{
				cancellationToken.ThrowIfCancellationRequested();
				int other = Random.Shared.Next(index + 1);
				(directories[index], directories[other]) = (directories[other], directories[index]);
			}
			foreach (DirectoryInfo child in directories)
			{
				foreach (FileInfo file in EnumerateCleanupFiles(child, cancellationToken))
				{
					yield return file;
				}
			}
		}

		private static bool MoveNextCleanupEntry(IEnumerator<FileSystemInfo> entries, CancellationToken cancellationToken)
		{
			cancellationToken.ThrowIfCancellationRequested();
			try
			{
				return entries.MoveNext();
			}
			catch (DirectoryNotFoundException)
			{
				return false;
			}
		}

		/// <summary>
		/// Get least recently accessed objects
		/// Assumes files on disk have the their last access timestamp up-to-date
		/// </summary>
		/// <param name="ns">Namespace, if set to null all namespaces will be scanned</param>
		/// <param name="maxResults">Max results to return. Note that the entire namespace will be scanned no matter what.</param>
		/// <param name="maxCountOfObjectsScanned">Max count of objects scanned before we stop.</param>
		/// <returns>Enumerable of least recently accessed objects as FileInfos</returns>
		public IEnumerable<FileInfo> GetLeastRecentlyAccessedObjects(NamespaceId? ns = null, int maxResults = 10_000, int maxCountOfObjectsScanned = 40_000_000)
		{
			// TODO: The maxCountOfObjectsScanned is not a ideal solution, we should likely find a solution were we do not have to read all objects into memory like this but rather can scan over them to determine a reasonable last write time cutoff
			string path = ns != null ? Path.Combine(GetRootDir(), ns.ToString()!) : GetRootDir();
			DirectoryInfo di = new DirectoryInfo(path);
			if (!di.Exists)
			{
				return Array.Empty<FileInfo>();
			}

			return EnumerateCacheFiles(di).Take(maxCountOfObjectsScanned).OrderBy(x => x.LastWriteTime).Take(maxResults);
		}

		/// <summary>
		/// Get estimated usage when eligible in Tracked mode, otherwise scan the cache root or given namespace
		/// </summary>
		/// <param name="ns">Namespace, if set to null the total size of all namespaces will be returned</param>
		/// <param name="forceScan">Bypass usage estimates for an independent disk measurement</param>
		/// <returns>Committed blob bytes when estimated; all cache file bytes, including upload temporary files, when scanned</returns>
		public async Task<long> CalculateDiskSpaceUsedAsync(NamespaceId? ns = null, bool forceScan = false)
		{
			return (await MeasureDiskSpaceUsageAsync(ns, forceScan)).Bytes;
		}

		private async Task<(long Bytes, string Source)> MeasureDiskSpaceUsageAsync(NamespaceId? ns, bool forceScan)
		{
			using TelemetrySpan scope = _tracer.StartActiveSpan("gc.filesystem.calc_disc_usage")
				.SetAttribute("operation.name", "gc.filesystem.calc_disc_usage");

			if (!forceScan && _usageTracker.Mode == FilesystemUsageTrackingMode.Tracked)
			{
				await InitializeUsageTrackingAsync(CancellationToken.None);
				long? estimate = await GetEligibleUsageEstimateAsync(ns);
				if (estimate.HasValue)
				{
					scope.SetAttribute("filesystem.usage.source", "estimate");
					return (estimate.Value, "estimate");
				}
			}
			scope.SetAttribute("filesystem.usage.source", "scan");

			string path = ns != null ? Path.Combine(GetRootDir(), ns.ToString()!) : GetRootDir();
			DirectoryInfo di = new DirectoryInfo(path);
			if (!di.Exists)
			{
				return (0, "scan");
			}

			long bytes = await Task.Run(() => EnumerateCacheFiles(di).Sum(x =>
			{
				try
				{
					return x.Length;
				}
				catch (FileNotFoundException)
				{
					// if the file has been gced we just ignore it
					return 0;
				}
			}));
			return (bytes, "scan");
		}

		private async Task<long?> GetEligibleUsageEstimateAsync(NamespaceId? ns)
		{
			if (ns.HasValue)
			{
				FilesystemUsageTracker.UsageReport report = _usageTracker.GetReport(ns.Value);
				return IsUsageEligible(report) ? report.EstimatedBytes : null;
			}

			// Discover directories too: a namespace without accounting must force a scan.
			long total = 0;
			try
			{
				await foreach (NamespaceId candidate in ListNamespaces())
				{
					FilesystemUsageTracker.UsageReport report = _usageTracker.GetReport(candidate);
					if (!IsUsageEligible(report) || report.EstimatedBytes > long.MaxValue - total)
					{
						return null;
					}
					total += report.EstimatedBytes;
				}
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
			{
				_logger.LogWarning(ex, "Unable to discover namespaces for filesystem usage estimates; falling back to a disk scan.");
				return null;
			}
			return total;
		}

		public IAsyncEnumerable<NamespaceId> ListNamespaces()
		{
			DirectoryInfo di = new DirectoryInfo(GetRootDir());
			if (!di.Exists)
			{
				return AsyncEnumerable.Empty<NamespaceId>();
			}

			return di.GetDirectories().Where(x => StringId.TryParse(x.Name, out _)).Select(x => new NamespaceId(x.Name)).ToAsyncEnumerable();
		}

		internal static bool IsCommittedBlob(FileInfo file)
		{
			return ContentHash.IsWellFormed(file.Name) && file.Directory?.Name.Equals(file.Name.Substring(2, 2), StringComparison.OrdinalIgnoreCase) == true
				&& file.Directory.Parent?.Name.Equals(file.Name.Substring(0, 2), StringComparison.OrdinalIgnoreCase) == true;
		}

		internal Task<BlobContents> MoveBufferedPayloadAndOpenAsync(NamespaceId ns, BlobId blobId, FilesystemBufferedPayload bufferedPayload, CancellationToken cancellationToken)
		{
			return GetBackend(ns).MoveBufferedPayloadAndOpenAsync(GetFilesystemPath(blobId), bufferedPayload, cancellationToken);
		}

		public async Task MoveBufferedPayloadAsync(NamespaceId ns, BlobId blobId, FilesystemBufferedPayload bufferedPayload, CancellationToken cancellationToken)
		{
			string path = GetFilesystemPath(blobId);
			await GetBackend(ns).MoveBufferedPayloadAsync(path, bufferedPayload, cancellationToken);
		}

		internal const string UsageIdentityFilename = ".filesystem-usage-id";
		internal const string UsageDirectoryName = ".filesystem-usage";
		private Guid? _usageIdentity;
		private bool _usageInitialized;
		internal string UsageCheckpointDirectory => Path.Combine(_rootDir, UsageDirectoryName);

		private bool IsUsageIdentity(FileInfo file) => file.Name == UsageIdentityFilename && file.DirectoryName == Path.TrimEndingDirectorySeparator(_rootDir);

		private IEnumerable<FileInfo> EnumerateCacheFiles(DirectoryInfo directory)
		{
			StringComparison comparison = OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal;
			return directory.EnumerateFiles("*", SearchOption.AllDirectories).Where(file => !IsUsageIdentity(file) && !file.FullName.StartsWith(_usageMetadataPrefix, comparison));
		}

		internal async Task InitializeUsageTrackingAsync(CancellationToken cancellationToken)
		{
			await _usageInitializationGate.WaitAsync(cancellationToken);
			try
			{
				await RestoreUsageTrackingAsync(cancellationToken);
			}
			finally
			{
				_usageInitializationGate.Release();
			}
		}

		private async Task RestoreUsageTrackingAsync(CancellationToken cancellationToken)
		{
			if (!_usageTracker.Enabled || _usageInitialized)
			{
				return;
			}
			try
			{
				await PrepareUsageStorageAsync(cancellationToken);
				foreach (string file in Directory.EnumerateFiles(UsageCheckpointDirectory, "*.bin"))
				{
					try
					{
						(NamespaceId ns, FilesystemUsageSnapshot snapshot, long timestamp) = await FilesystemUsageCheckpoint.ReadAsync(file, _usageIdentity!.Value, cancellationToken);
						using (snapshot)
						{
							FilesystemUsageTrackingSettings settings = _settings.CurrentValue.UsageTracking;
							ValidateUsageSettings(settings);
							// A recent unfinished first sweep has no completion timestamp yet.
							// Preserve its cursor and partial coverage so restarts still make progress.
							if (!IsRecent(timestamp, settings.MaxRestoredCheckpointAge)
								|| (snapshot.LastReconciliationTicks != 0 && !IsRecent(snapshot.LastReconciliationTicks, settings.MaxReconciliationAge)))
							{
								// Keep useful bytes, but saving again must not refresh stale coverage.
								Array.Clear(snapshot.MeasuredLeaves);
								snapshot.NextLeaf = 0;
								snapshot.LastReconciliationTicks = 0;
								_logger.LogInformation("Restored filesystem usage for {Namespace} requires remeasurement because the checkpoint or reconciliation is stale", ns);
							}
							_usageTracker.RestoreNamespace(ns, snapshot, timestamp);
						}
					}
					catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException or ArgumentException or OverflowException or FormatException)
					{
						_logger.LogWarning(ex, "Ignoring invalid filesystem usage checkpoint {Path}; background measurement will recover usage", file);
					}
				}
			}
			catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException)
			{
				_logger.LogWarning(ex, "Unable to restore filesystem usage checkpoints; background measurement remains enabled");
			}
			_usageInitialized = true;
		}

		private async Task PrepareUsageStorageAsync(CancellationToken cancellationToken)
		{
			Directory.CreateDirectory(UsageCheckpointDirectory);
			CleanupUsageTemporaryFiles(cancellationToken);
			if (_usageIdentity.HasValue)
			{
				return;
			}
			string path = Path.Combine(_rootDir, UsageIdentityFilename);
			bool replaceInvalidIdentity = File.Exists(path) && new FileInfo(path).Length != 16;
			if (!File.Exists(path) || replaceInvalidIdentity)
			{
				string temporary = Path.Combine(UsageCheckpointDirectory, Guid.NewGuid().ToString("N") + ".identity.tmp");
				try
				{
					await using (FileStream stream = new FileStream(temporary, FileMode.CreateNew, FileAccess.Write, FileShare.None, 4096, FileOptions.Asynchronous | FileOptions.WriteThrough))
					{
						await stream.WriteAsync(Guid.NewGuid().ToByteArray(), cancellationToken);
						await stream.FlushAsync(cancellationToken);
					}
					try
					{
						File.Move(temporary, path, overwrite: replaceInvalidIdentity);
					}
					catch (IOException) when (!replaceInvalidIdentity && File.Exists(path))
					{
						// Another process created the identity during a rolling deployment.
					}
				}
				finally
				{
					FilesystemUsageCheckpoint.TryDeleteTemporaryFile(temporary);
				}
			}
			await using (FileStream stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read, 4096, FileOptions.Asynchronous))
			{
				if (stream.Length != 16)
				{
					throw new InvalidDataException("Invalid filesystem cache identity marker.");
				}
				byte[] identity = new byte[16];
				await stream.ReadExactlyAsync(identity, cancellationToken);
				_usageIdentity = new Guid(identity);
			}
		}

		private void CleanupUsageTemporaryFiles(CancellationToken cancellationToken)
		{
			// Allow an overlapping process ample time to finish its current metadata write.
			DateTime cutoff = DateTime.UtcNow.AddHours(-1);
			try
			{
				foreach (FileInfo file in new DirectoryInfo(UsageCheckpointDirectory).EnumerateFiles("*.tmp"))
				{
					cancellationToken.ThrowIfCancellationRequested();
					if (file.LastWriteTimeUtc < cutoff)
					{
						FilesystemUsageCheckpoint.TryDeleteTemporaryFile(file.FullName);
					}
				}
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
			{
				_logger.LogWarning(ex, "Unable to clean abandoned filesystem usage temporary files; retrying on the next checkpoint interval");
			}
		}

		internal async Task SaveUsageCheckpointsAsync(CancellationToken cancellationToken)
		{
			if (!_usageTracker.Enabled)
			{
				return;
			}
			try
			{
				await InitializeUsageTrackingAsync(cancellationToken);
				await PrepareUsageStorageAsync(cancellationToken);
				foreach ((NamespaceId ns, FilesystemUsageTracker.NamespaceAccountingState usage) in _usageTracker.Namespaces)
				{
					cancellationToken.ThrowIfCancellationRequested();
					if (!Directory.Exists(GetFilesystemPath(ns).FullName))
					{
						continue;
					}
					try
					{
						using FilesystemUsageSnapshot snapshot = usage.CreateSnapshot();
						long timestamp = DateTime.UtcNow.Ticks;
						await FilesystemUsageCheckpoint.WriteAsync(Path.Combine(UsageCheckpointDirectory, FilesystemUsageCheckpoint.Filename(ns)), _usageIdentity!.Value, ns, snapshot, timestamp, cancellationToken);
						usage.CheckpointSaved(timestamp);
					}
					catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException)
					{
						_logger.LogWarning(ex, "Unable to save filesystem usage checkpoint for {Namespace}; retrying on the next checkpoint interval", ns);
					}
				}
			}
			catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException)
			{
				_logger.LogWarning(ex, "Unable to prepare filesystem usage checkpoint storage; live accounting remains active");
			}
		}

		public async Task RunMaintenanceAsync(CancellationToken cancellationToken)
		{
			if (!_usageTracker.Enabled)
			{
				return;
			}
			List<NamespaceId> namespaces = new List<NamespaceId>();
			long lastMaintenance = 0;
			long lastCheckpoint = Stopwatch.GetTimestamp();
			async Task MaintainAsync(CancellationToken token)
			{
				if (lastMaintenance != 0 && Stopwatch.GetElapsedTime(lastMaintenance) < TimeSpan.FromSeconds(30))
				{
					return;
				}
				lastMaintenance = Stopwatch.GetTimestamp();
				try
				{
					HashSet<NamespaceId> discovered = new HashSet<NamespaceId>();
					await foreach (NamespaceId ns in ListNamespaces().WithCancellation(token))
					{
						discovered.Add(ns);
					}
					ReconcileDiscoveredNamespaces(discovered);
					namespaces = discovered.OrderBy(ns => ns.ToString(), StringComparer.Ordinal).ToList();
				}
				catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
				{
					_logger.LogWarning(ex, "Unable to discover filesystem namespaces; retrying background usage measurement");
				}
				if (Stopwatch.GetElapsedTime(lastCheckpoint) >= TimeSpan.FromMinutes(5))
				{
					await SaveUsageCheckpointsAsync(token);
					lastCheckpoint = Stopwatch.GetTimestamp();
				}
			}
			UsageScanBudget budget = new UsageScanBudget(MaintainAsync);
			try
			{
				await InitializeUsageTrackingAsync(cancellationToken);
				while (!cancellationToken.IsCancellationRequested)
				{
					await MaintainAsync(cancellationToken);
					if (namespaces.Count == 0)
					{
						await Task.Delay(TimeSpan.FromSeconds(1), cancellationToken);
						continue;
					}
					// Maintenance replaces the list rather than modifying the active iteration.
					foreach (NamespaceId ns in namespaces)
					{
						FileStorageBackend backend = GetBackend(ns);
						int leaf = backend.Usage.NextLeaf;
						await backend.ReconcileLeafAsync(leaf, budget.YieldAsync, cancellationToken);
						backend.Usage.AdvanceCursor(leaf);
						if (backend.Usage.NextLeaf == 0)
						{
							_logger.LogInformation("Filesystem usage reconciliation completed for {Namespace}: {EstimatedBytes} estimated bytes, {Coverage} coverage, {ScanChurnBytes} scan churn bytes", ns, backend.Usage.EstimatedBytes, backend.Usage.Coverage, backend.Usage.ScanChurnBytes);
						}
						await budget.YieldAsync(cancellationToken);
					}
				}
			}
			catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
			{
				// Preserve completed leaves and resume the interrupted leaf after restart.
			}
			finally
			{
				using CancellationTokenSource finalSave = new CancellationTokenSource(TimeSpan.FromSeconds(5));
				try
				{
					if (_usageInitialized)
					{
						await SaveUsageCheckpointsAsync(finalSave.Token);
					}
				}
				catch (OperationCanceledException) when (finalSave.IsCancellationRequested)
				{
					_logger.LogWarning("Filesystem usage shutdown checkpoint exceeded its time budget");
				}
			}
		}

		internal void ReconcileDiscoveredNamespaces(HashSet<NamespaceId> discovered)
		{
			foreach ((NamespaceId ns, FilesystemUsageTracker.NamespaceAccountingState usage) in _usageTracker.Namespaces)
			{
				if (discovered.Contains(ns))
				{
					continue;
				}
				if (Directory.Exists(GetFilesystemPath(ns).FullName))
				{
					discovered.Add(ns);
					continue;
				}
				usage.Reset(knownEmpty: true);
				File.Delete(Path.Combine(UsageCheckpointDirectory, FilesystemUsageCheckpoint.Filename(ns)));
			}
		}

		private sealed class UsageScanBudget
		{
			private readonly Func<CancellationToken, Task> _maintenance;
			private readonly Stopwatch _work = Stopwatch.StartNew();
			private int _entries;

			internal UsageScanBudget(Func<CancellationToken, Task> maintenance) => _maintenance = maintenance;

			internal async ValueTask YieldAsync(CancellationToken cancellationToken)
			{
				cancellationToken.ThrowIfCancellationRequested();
				if (++_entries < 1000 && _work.Elapsed < TimeSpan.FromMilliseconds(50))
				{
					return;
				}
				// Cooperative 10% duty budget. A single filesystem syscall is not interruptible.
				TimeSpan pause = TimeSpan.FromMilliseconds(Math.Min(1000, _work.Elapsed.TotalMilliseconds * 9));
				await Task.Delay(pause, cancellationToken);
				await _maintenance(cancellationToken);
				_entries = 0;
				_work.Restart();
			}
		}
	}

	public class FileStorageBackend : IStorageBackend, IDisposable
	{
		private readonly ILogger _logger;
		private readonly DirectoryReference _baseDir;
		private readonly NamespaceId _namespaceId;
		private readonly Lazy<FilesystemUsageTracker.NamespaceAccountingState> _usage;
		private readonly ReaderWriterLockSlim _lifetime = new ReaderWriterLockSlim();
		private readonly object[] _mutationGates;

		private const int DefaultBufferSize = 4096;
		// Match BlobId's formatter, including its persisted directory casing.
		private static readonly string[] s_hashDirectories = Enumerable.Range(0, 256).Select(value => StringUtils.FormatAsHexString(new[] { (byte)value })).ToArray();

		public FileStorageBackend(DirectoryReference baseDir, NamespaceId ns, ILogger<FileStorageBackend> logger, FilesystemUsageTracker usageTracker, object[] mutationGates)
		{
			_logger = logger;
			_baseDir = baseDir;
			_namespaceId = ns;
			_mutationGates = mutationGates;
			_usage = new Lazy<FilesystemUsageTracker.NamespaceAccountingState>(() => usageTracker.RegisterNamespace(ns, knownEmpty: !_baseDir.ToDirectoryInfo().Exists));
		}

		public void Dispose()
		{
			Dispose(true);
			GC.SuppressFinalize(this);
		}

		protected virtual void Dispose(bool disposing)
		{
			if (disposing)
			{
				_lifetime.Dispose();
			}
		}

		/// <summary>Only final synchronous file operations run under these gates, never streaming or enumeration.</summary>
		private T WithMutation<T>(string path, Func<LeafUsageContext, T> action)
		{
			FilesystemUsageTracker.NamespaceAccountingState usage = _usage.Value;
			int leaf = Convert.ToInt32(Path.GetFileName(path).Substring(0, 4), 16);
			_lifetime.EnterReadLock();
			try
			{
				lock (_mutationGates[HashCode.Combine(_namespaceId, leaf) & (_mutationGates.Length - 1)])
				{
					return action(new LeafUsageContext(usage, leaf));
				}
			}
			finally
			{
				_lifetime.ExitReadLock();
			}
		}

		internal void DeleteNamespace(Action deleteDirectory, CancellationToken cancellationToken)
		{
			FilesystemUsageTracker.NamespaceAccountingState usage = _usage.Value;
			_lifetime.EnterWriteLock();
			try
			{
				cancellationToken.ThrowIfCancellationRequested();
				try
				{
					deleteDirectory();
					usage.Reset(knownEmpty: true);
				}
				catch
				{
					// A recursive delete may have partially succeeded. Invalidate coverage.
					usage.Reset(knownEmpty: false);
					throw;
				}
			}
			finally
			{
				_lifetime.ExitWriteLock();
			}
		}

		private readonly struct LeafUsageContext
		{
			private readonly FilesystemUsageTracker.NamespaceAccountingState _usage;
			private readonly int _leaf;

			internal LeafUsageContext(FilesystemUsageTracker.NamespaceAccountingState usage, int leaf)
			{
				_usage = usage;
				_leaf = leaf;
			}

			internal void Record(long delta) => _usage.Record(_leaf, delta);
			internal void MarkUncertain() => _usage.MarkUncertain(_leaf);
		}

		public static FileInfo GetFilesystemPath(string rootDir, NamespaceId ns, BlobId blob)
		{
			const int CountOfCharactersPerDirectory = 2;
			string objectName = blob.ToString();
			string firstPart = objectName.Substring(0, CountOfCharactersPerDirectory);
			string secondPart = objectName.Substring(CountOfCharactersPerDirectory, CountOfCharactersPerDirectory);
			string fileName = objectName;

			return new FileInfo(Path.Combine(rootDir, ns.ToString(), firstPart, secondPart, fileName));
		}

		public FileInfo GetFilesystemPath(string path)
		{
			return FileReference.Combine(_baseDir, path).ToFileInfo();
		}

		public DirectoryInfo GetFilesystemPath(NamespaceId ns)
		{
			return new DirectoryInfo(Path.Combine(_baseDir.ParentDirectory!.FullName, ns.ToString()));
		}

		static readonly string s_processSuffix = Guid.NewGuid().ToString();
		static int s_uniqueId = 0;
		private static readonly ConcurrentDictionary<string, byte> s_activeTemporaryFiles = new ConcurrentDictionary<string, byte>(OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal);

		internal static bool IsTemporaryFileActive(string path) => s_activeTemporaryFiles.ContainsKey(path);

		private static void ReserveTemporaryFile(string path)
		{
			if (!s_activeTemporaryFiles.TryAdd(path, 0))
			{
				throw new IOException("Temporary cache path is already in use");
			}
		}

		public async Task WriteAsync(string path, Stream content, CancellationToken cancellationToken = default)
		{
			FileInfo destination = GetFilesystemPath(path);
			int uniqueId = Interlocked.Increment(ref s_uniqueId);
			string temporaryPath = $"{destination.FullName}.{s_processSuffix}.{uniqueId}";
			FileStream? stream = null;
			ReserveTemporaryFile(temporaryPath);
			try
			{
				stream = WithMutation<FileStream?>(path, _ =>
				{
					cancellationToken.ThrowIfCancellationRequested();
					if (File.Exists(destination.FullName))
					{
						UpdateLastWriteTime(destination.FullName, DateTime.UnixEpoch);
						return null;
					}
					destination.Directory!.Create();
					return new FileStream(temporaryPath, FileMode.CreateNew, FileAccess.Write, FileShare.Read, DefaultBufferSize, FileOptions.Asynchronous | FileOptions.SequentialScan);
				});
				if (stream == null)
				{
					return;
				}
				await using (stream)
				{
					await content.CopyToAsync(stream, cancellationToken);
				}
				WithMutation(path, usageContext =>
				{
					cancellationToken.ThrowIfCancellationRequested();
					PublishFile(temporaryPath, destination, overwrite: false, usageContext);
					return true;
				});
			}
			finally
			{
				try
				{
					if (stream != null)
					{
						RemoveTemporaryFile(temporaryPath);
					}
				}
				finally
				{
					s_activeTemporaryFiles.TryRemove(temporaryPath, out _);
				}
			}
		}

		private void RemoveTemporaryFile(string temporaryPath)
		{
			try
			{
				File.Delete(temporaryPath);
			}
			catch (DirectoryNotFoundException)
			{
				// Namespace deletion already removed this upload's temporary file.
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
			{
				_logger.LogWarning(ex, "Unable to remove filesystem upload temporary file {Path}", temporaryPath);
			}
		}

		private void PublishFile(string source, FileInfo destination, bool overwrite, LeafUsageContext usageContext)
		{
			try
			{
				destination.Refresh();
				if (!overwrite && destination.Exists)
				{
					return;
				}
				long previousLength = destination.Exists ? destination.Length : 0;
				long publishedLength = new FileInfo(source).Length;
				File.Move(source, destination.FullName, overwrite);
				usageContext.Record(publishedLength - previousLength);
				UpdateLastWriteTime(destination.FullName, DateTime.UnixEpoch);
				if (publishedLength == 0)
				{
					_logger.LogWarning("0 byte file published as {Path}", destination.FullName);
				}
			}
			catch (IOException) when (File.Exists(destination.FullName))
			{
				// Preserve the existing blob when another writer wins publication or an
				// open Windows reader prevents replacement. Shared-root Legacy mode relies on this.
				usageContext.MarkUncertain();
			}
			catch (UnauthorizedAccessException) when ((!overwrite || OperatingSystem.IsWindows()) && File.Exists(destination.FullName))
			{
				// Windows can report access denied rather than a sharing violation when an
				// open reader prevents replacement. Keep the existing blob in that case too.
				usageContext.MarkUncertain();
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
			{
				usageContext.MarkUncertain();
				throw;
			}
		}

		/// <summary>
		/// Update the last modified/write time that is used for determining when file was last accessed
		/// 
		/// Using access time is tricky as many file systems disable that for performance reasons.
		/// A new blob written to disk should be set with the oldest possible write time.
		/// This will ensure sorting of least recently accessed files during garbage collection works as intended.
		/// The write time update will happen async without any waiting to prevent blocking the critical path
		/// as it's best-effort only.
		/// </summary>
		/// <param name="filePath"></param>
		/// <param name="lastAccessed">Time the file was last accessed</param>
		private static void UpdateLastWriteTime(string filePath, DateTime lastAccessed)
		{
			try
			{
				File.SetLastWriteTimeUtc(filePath, lastAccessed);
			}
			catch (FileNotFoundException)
			{
				// it is okay if the file does not exist anymore, that just means it got gced
			}
		}

		public Task<BlobContents?> TryReadAsync(string path, LastAccessTrackingFlags flags, CancellationToken cancellationToken = default)
		{
			_ = _usage.Value;
			cancellationToken.ThrowIfCancellationRequested();
			// Cache reads may race eviction; a disappearing file is a cache miss.
			try
			{
				return Task.FromResult<BlobContents?>(OpenContents(path, flags));
			}
			catch (FileNotFoundException)
			{
				return Task.FromResult<BlobContents?>(null);
			}
			catch (DirectoryNotFoundException)
			{
				return Task.FromResult<BlobContents?>(null);
			}
		}

		private BlobContents OpenContents(string path, LastAccessTrackingFlags flags)
		{
			FileInfo filePath = GetFilesystemPath(path);
			if (flags == LastAccessTrackingFlags.DoTracking)
			{
				UpdateLastWriteTime(filePath.FullName, DateTime.UtcNow);
			}
			FileStream stream = new FileStream(filePath.FullName, FileMode.Open, FileAccess.Read, FileShare.Read, DefaultBufferSize, FileOptions.Asynchronous | FileOptions.SequentialScan);
			try
			{
				// The returned BlobContents owns the stream from this point onward.
				return new BlobContents(stream, stream.Length, localPath: $"{_namespaceId}/{path}", absolutePath: filePath.FullName);
			}
			catch
			{
				stream.Dispose();
				throw;
			}
		}

		public Task<bool> ExistsAsync(string path, CancellationToken cancellationToken = default)
		{
			FileInfo filePath = GetFilesystemPath(path);

			return Task.FromResult(File.Exists(filePath.FullName));
		}

		public Task DeleteAsync(string path, CancellationToken cancellationToken = default)
		{
			DeleteIfOlder(path, cutoff: null, cancellationToken);
			return Task.CompletedTask;
		}

		internal long? DeleteIfOlder(string path, DateTime? cutoff, CancellationToken cancellationToken)
		{
			return WithMutation<long?>(path, usageContext =>
			{
				cancellationToken.ThrowIfCancellationRequested();
				FileInfo file = GetFilesystemPath(path);
				try
				{
					file.Refresh();
					if (!file.Exists || (cutoff != null && file.LastWriteTime >= cutoff.Value))
					{
						return null;
					}
					long length = file.Length;
					file.Delete();
					usageContext.Record(-length);
					return length;
				}
				catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
				{
					usageContext.MarkUncertain();
					throw;
				}
			});
		}

		public IAsyncEnumerable<(string, DateTime)> ListAsync(CancellationToken cancellationToken = default)
		{
			return DoListOldObjects().ToAsyncEnumerable();
		}

		private IEnumerable<(string, DateTime)> DoListOldObjects()
		{
			DirectoryInfo di = _baseDir.ToDirectoryInfo();
			if (!di.Exists)
			{
				yield break;
			}

			foreach (FileInfo file in di.EnumerateFiles("*", SearchOption.AllDirectories).Where(FileSystemStore.IsCommittedBlob))
			{
				string path = new FileReference(file).MakeRelativeTo(_baseDir).Replace(Path.DirectorySeparatorChar, '/');
				yield return (path, file.LastWriteTime);
			}
		}

		public Task<BlobMetadata> GetMetadata(string path)
		{
			FileInfo fileInfo = GetFilesystemPath(path);
			return Task.FromResult(new BlobMetadata(fileInfo.Length, fileInfo.CreationTime));
		}

		public Task MoveBufferedPayloadAsync(string path, FilesystemBufferedPayload bufferedPayload, CancellationToken cancellationToken)
		{
			PublishBufferedPayload(path, bufferedPayload, openContents: false, cancellationToken);
			return Task.CompletedTask;
		}

		internal Task<BlobContents> MoveBufferedPayloadAndOpenAsync(string path, FilesystemBufferedPayload bufferedPayload, CancellationToken cancellationToken)
		{
			return Task.FromResult(PublishBufferedPayload(path, bufferedPayload, openContents: true, cancellationToken)!);
		}

		private BlobContents? PublishBufferedPayload(string path, FilesystemBufferedPayload bufferedPayload, bool openContents, CancellationToken cancellationToken)
		{
			FileInfo destination = GetFilesystemPath(path);
			int uniqueId = Interlocked.Increment(ref s_uniqueId);
			string temporaryPath = $"{destination.FullName}.{s_processSuffix}.{uniqueId}";
			ReserveTemporaryFile(temporaryPath);
			try
			{
				WithMutation(path, _ =>
				{
					cancellationToken.ThrowIfCancellationRequested();
					destination.Directory!.Create();
					return true;
				});
				// File.Move may copy across volumes. Stage outside the mutation gate so a
				// slow or failed copy never blocks mutations or exposes a partial committed blob.
				File.Move(bufferedPayload.TempFile.FullName, temporaryPath);
				return WithMutation(path, usageContext =>
				{
					cancellationToken.ThrowIfCancellationRequested();
					PublishFile(temporaryPath, destination, overwrite: true, usageContext);
					// Keep eviction excluded until the reader owns an open handle.
					return openContents ? OpenContents(path, LastAccessTrackingFlags.DoTracking) : null;
				});
			}
			finally
			{
				try
				{
					RemoveTemporaryFile(temporaryPath);
				}
				finally
				{
					s_activeTemporaryFiles.TryRemove(temporaryPath, out _);
				}
			}
		}

		internal FilesystemUsageTracker.NamespaceAccountingState Usage => _usage.Value;

		internal async Task ReconcileLeafAsync(int leaf, Func<CancellationToken, ValueTask> yieldAsync, CancellationToken cancellationToken)
		{
			if ((uint)leaf >= FilesystemUsageTracker.LeafCount)
			{
				throw new ArgumentOutOfRangeException(nameof(leaf));
			}
			cancellationToken.ThrowIfCancellationRequested();
			FilesystemUsageTracker.NamespaceAccountingState usage = Usage;
			usage.BeginScan(leaf);
			long? measured = null;
			bool cancelled = false;
			try
			{
				DirectoryInfo directory = new DirectoryInfo(Path.Combine(_baseDir.FullName, s_hashDirectories[leaf >> 8], s_hashDirectories[leaf & 255]));
				if (!directory.Exists)
				{
					measured = 0;
					return;
				}
				long bytes = 0;
				// Keep the enumerator alive across yields; do not restart a busy directory.
				foreach (FileInfo file in directory.EnumerateFiles())
				{
					cancellationToken.ThrowIfCancellationRequested();
					if (FileSystemStore.IsCommittedBlob(file))
					{
						try
						{
							bytes = checked(bytes + file.Length);
						}
						catch (FileNotFoundException)
						{
							// GC can remove a file after enumeration.
						}
					}
					await yieldAsync(cancellationToken);
				}
				measured = bytes;
			}
			catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
			{
				cancelled = true;
				throw;
			}
			catch (DirectoryNotFoundException)
			{
				measured = 0;
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or OverflowException)
			{
				_logger.LogWarning(ex, "Unable to measure filesystem leaf {Leaf} in {Namespace}; retaining its previous estimate", leaf, _namespaceId);
			}
			finally
			{
				// Coordinate only the short accounting update, never directory enumeration.
				lock (_mutationGates[HashCode.Combine(_namespaceId, leaf) & (_mutationGates.Length - 1)])
				{
					if (cancelled)
					{
						usage.CancelScan(leaf);
					}
					else
					{
						usage.CompleteScan(leaf, measured);
					}
				}
			}
		}
	}
}
