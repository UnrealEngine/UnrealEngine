// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Implementation;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;

namespace Jupiter.DataStore;

public class FilesystemDataStoreTableLog : IDataStoreTableLog, IDataStoreHydrationSource, IDisposable
{
	private readonly IOptionsMonitor<DataStoreSettings> _settings;
	private readonly IOptionsMonitor<GCSettings> _gcSettings;
	private readonly IDataStoreObjectStore _objectStore;
	private readonly ILogger<FilesystemDataStoreTableLog> _logger;
	private readonly KeyspaceId _keyspaceId;
	private readonly TableType _type;
	private readonly string _prefix;
	private readonly ReaderWriterLockSlim _rwLock;
	private readonly SemaphoreSlim _flushGate = new(1, 1);
	private readonly object _retentionLock = new();
	private readonly Dictionary<string, int> _activeFiles = new(StringComparer.OrdinalIgnoreCase);
	private readonly List<HashSet<string>> _remoteRetentionSweeps = new();
	private readonly Dictionary<string, TaskCompletionSource> _remoteDeletes = new(StringComparer.OrdinalIgnoreCase);
	private DataStoreSegmentId _segmentId;

	private FilesystemTableWriter? _currentLogWriter;
	private readonly string _remotePathBase;

	internal const int MaxObjectSize = 65536;
		
	public FilesystemDataStoreTableLog(IOptionsMonitor<DataStoreSettings> settings, IOptionsMonitor<GCSettings> gcSettings, IDataStoreObjectStore objectStore, ILogger<FilesystemDataStoreTableLog> logger, KeyspaceId keyspaceId, TableType type, string prefix)
	{
		_settings = settings;
		_gcSettings = gcSettings;
		_objectStore = objectStore;
		_logger = logger;
		_keyspaceId = keyspaceId;
		_type = type;
		_prefix = prefix;
		SegmentId = DataStoreSegmentId.NewId();
		_rwLock = new ReaderWriterLockSlim();
		_remotePathBase = $"Objects/{_type}/{_keyspaceId}/{_prefix}/";

	}

	protected virtual void Dispose(bool disposing)
	{
		if (disposing)
		{
			_rwLock.Dispose();
			_flushGate.Dispose();
			_currentLogWriter?.Dispose();
		}
	}

	public void Dispose()
	{
		Dispose(true);
		GC.SuppressFinalize(this);
	}

	private FilesystemTableWriter GetFileWriter()
	{
		if (_currentLogWriter != null)
		{
			return _currentLogWriter;
		}

		FilesystemTableWriter writer = new FilesystemTableWriter(GetStateDirectory(), SegmentId);
		_currentLogWriter = writer;
		return _currentLogWriter;
	}

	public Task InsertAsync(DataStorePartitionKey key, byte[] data, CancellationToken cancellationToken = default)
	{
		if (data.Length > MaxObjectSize)
		{
			throw new NotImplementedException($"Objects needs to be smaller then {MaxObjectSize}");
		}

		try
		{
			_rwLock.EnterWriteLock();

			FilesystemTableWriter writer = GetFileWriter();
			writer.Insert(key, data);
		}
		finally
		{
			_rwLock.ExitWriteLock();
		}

		return Task.CompletedTask;
	}

	private static string GetRootDir(IOptionsMonitor<DataStoreSettings> settings)
	{
		return PathUtil.ResolvePath(settings.CurrentValue.RootDir);
	}

	internal DirectoryInfo GetStateDirectory()
	{
		return new DirectoryInfo(Path.Combine(GetRootDir(_settings), _type.ToString(), _keyspaceId.ToString(), _prefix));
	}
	
	/*private FileInfo GetFilePathIndex(CbObjectId generation)
	{
		string path = Path.ChangeExtension(GetStateDirectory().FullName, generation.ToString() + ".index");
		return new FileInfo(path);
	}*/

	public async IAsyncEnumerable<(DataStoreSegmentId, DataStorePartitionKey, byte[])> GetEntriesAsync(DataStoreSegmentId? startSegment = null, Action<DataStoreSegmentId, Exception>? onSegmentSkipped = null, [EnumeratorCancellation] CancellationToken cancellationToken = default)
	{
		(Dictionary<DataStoreSegmentId, string> knownGenerations, List<DataStoreSegmentId> orderedSegments, int startIndex) = GetReplaySegments(startSegment);
		// Read once for the whole replay rather than per segment, so every segment of one replay is read the same way
		// even if the setting is changed underneath it.
		int entryBatchSize = _settings.CurrentValue.SegmentReadEntryBatchSize;

		bool readAhead = _settings.CurrentValue.SegmentReadAheadEnabled;

		// One segment is opened and its first read started while the previous one is still being replayed. The reader
		// double buffers within a segment but had nothing in flight across a segment boundary, so every boundary left
		// the drive idle for a round trip - which a log made of thousands of segments pays thousands of times.
		//
		// Depth one and strictly ordered: exactly one extra read is outstanding, only one segment is ever being parsed,
		// and segments are still replayed in the same order. That is the queue depth the in-segment double buffering
		// already runs at, not concurrent segment prefetching.
		PendingSegment? pending = null;
		try
		{
			for (int segmentIndex = startIndex; segmentIndex < orderedSegments.Count; segmentIndex++)
			{
				DataStoreSegmentId segmentId = orderedSegments[segmentIndex];
				PendingSegment segment = pending ?? OpenSegment(segmentId, knownGenerations[segmentId], entryBatchSize, cancellationToken);
				pending = null;

				if (cancellationToken.IsCancellationRequested)
				{
					await segment.DisposeAsync();
					yield break;
				}

				// Started before this segment is replayed rather than after, which is the whole point - the next
				// segment's first read overlaps this segment's parse instead of following it.
				if (readAhead && segmentIndex + 1 < orderedSegments.Count)
				{
					DataStoreSegmentId nextSegmentId = orderedSegments[segmentIndex + 1];
					pending = OpenSegment(nextSegmentId, knownGenerations[nextSegmentId], entryBatchSize, cancellationToken);
				}

				await using (segment)
				{
					if (segment.Entries == null)
					{
						// could not be opened at all - it is being written by another instance
						continue;
					}

					// Driven manually rather than with await foreach so a segment that cannot be read costs only that
					// segment - letting the throw escape aborts the whole replay, and since a cold load is all or
					// nothing that leaves the partition empty but still marked hydrated. A yield return cannot sit
					// inside a try/catch, hence the enumerator.
					bool firstEntry = true;
					while (true)
					{
						(DataStorePartitionKey Key, byte[] Payload) current;
						try
						{
							// the opening move was started when the segment was opened, so it is awaited rather than issued
							bool moved = firstEntry ? await segment.FirstMove! : await segment.Entries.MoveNextAsync();
							firstEntry = false;
							if (!moved)
							{
								break;
							}

							current = segment.Entries.Current;
						}
						catch (Exception e) when (e is InvalidStreamException or EndOfStreamException)
						{
							// EndOfStreamException is the zero length or truncated header case, which is not an
							// InvalidStreamException and used to escape and fault the hydration permanently
							_logger.LogWarning(e, "Skipping unreadable segment {Segment} of table {Type} {Keyspace} {Prefix}. The entries it held are lost from the replay", segmentId, _type, _keyspaceId, _prefix);
							onSegmentSkipped?.Invoke(segmentId, e);
							break;
						}

						yield return (segmentId, current.Key, current.Payload);
					}
				}
			}
		}
		finally
		{
			// the caller can walk away mid replay, which leaves a segment opened and read for nothing
			if (pending != null)
			{
				await pending.DisposeAsync();
			}
		}
	}

	private (Dictionary<DataStoreSegmentId, string> Paths, List<DataStoreSegmentId> Segments, int StartIndex) GetReplaySegments(DataStoreSegmentId? startSegment)
	{
		DirectoryInfo di = GetStateDirectory();

		if (!di.Exists)
		{
			return (new Dictionary<DataStoreSegmentId, string>(), new List<DataStoreSegmentId>(), 0);
		}

		Dictionary<DataStoreSegmentId, string> knownGenerations = new Dictionary<DataStoreSegmentId, string>();
			
		foreach (string fullpath in Directory.EnumerateFiles(di.FullName,"*.bulk"))
		{
			string filename = Path.GetFileName(fullpath);
			string s = filename.Substring(0, filename.Length - 5);
			DataStoreSegmentId segmentId = DataStoreSegmentId.Parse(s);

			knownGenerations[segmentId] = fullpath;
		}

		// Replay the segments oldest first.
		// Segment ids are only an approximation of write order: the timestamp they carry has second granularity and ties
		// are broken by a per-process serial, so two segments written by different pods within the same second can sort
		// either way round. That is inherent to the id and unchanged by this ordering - what this does guarantee is that
		// a segment written a second or more after another is applied after it, which is the case that decides which
		// value for a key survives in practice.
		List<DataStoreSegmentId> orderedSegments = new List<DataStoreSegmentId>(knownGenerations.Keys);
		orderedSegments.Sort();

		int startIndex = 0;
		if (startSegment != null)
		{
			startIndex = orderedSegments.IndexOf(startSegment.Value);
			if (startIndex == -1)
			{
				// The segment we last read is gone - most likely garbage collected, as GC removes the oldest segments
				// first. We have no way to tell which entries have already been applied, so replay everything rather
				// than yielding nothing at all.
				_logger.LogInformation("Start segment {StartSegment} no longer exists for table {Type} {Keyspace} {Prefix}, replaying all {SegmentCount} segments instead", startSegment.Value, _type, _keyspaceId, _prefix, orderedSegments.Count);
				startIndex = 0;
			}

			// note that the start segment itself is replayed again, applying an entry twice is idempotent
		}

		return (knownGenerations, orderedSegments, startIndex);
	}

	Task IDataStoreHydrationSource.ReplayPayloadsAsync(DataStorePayloadSink sink, DataStoreSegmentId? startSegment,
		Action<DataStoreSegmentId, Exception>? onSegmentSkipped, CancellationToken cancellationToken)
		=> ReplayPayloadsAsync(sink, startSegment, onSegmentSkipped, cancellationToken);

	/// <summary>Replays borrowed payloads in order. Prefetch performs I/O only, never consumer calls.</summary>
	internal async Task ReplayPayloadsAsync(DataStorePayloadSink sink, DataStoreSegmentId? startSegment = null,
		Action<DataStoreSegmentId, Exception>? onSegmentSkipped = null, CancellationToken cancellationToken = default)
	{
		cancellationToken.ThrowIfCancellationRequested();
		(Dictionary<DataStoreSegmentId, string> paths, List<DataStoreSegmentId> segments, int startIndex) = GetReplaySegments(startSegment);
		bool readAhead = _settings.CurrentValue.SegmentReadAheadEnabled;
		PendingPayloadSegment? pending = null;
		try
		{
			for (int index = startIndex; index < segments.Count; index++)
			{
				cancellationToken.ThrowIfCancellationRequested();
				DataStoreSegmentId segmentId = segments[index];
				await using PendingPayloadSegment segment = pending ?? OpenPayloadSegment(segmentId, paths[segmentId], cancellationToken);
				pending = null;
				if (readAhead && index + 1 < segments.Count)
				{
					DataStoreSegmentId next = segments[index + 1];
					pending = OpenPayloadSegment(next, paths[next], cancellationToken);
				}
				if (segment.Prepared == null)
				{
					continue;
				}
				try
				{
					await segment.Prepared.ReplayAsync(sink);
				}
				catch (Exception exception) when ((exception is InvalidStreamException or EndOfStreamException)
					&& !ReferenceEquals(exception, sink.Failure))
				{
					_logger.LogWarning(exception, "Skipping unreadable segment {Segment} of table {Type} {Keyspace} {Prefix}. The entries it held are lost from the replay", segmentId, _type, _keyspaceId, _prefix);
					onSegmentSkipped?.Invoke(segmentId, exception);
				}
			}
			cancellationToken.ThrowIfCancellationRequested();
		}
		finally
		{
			if (pending != null)
			{
				await pending.DisposeAsync();
			}
		}
	}

	private PendingPayloadSegment OpenPayloadSegment(DataStoreSegmentId segmentId, string path, CancellationToken cancellationToken)
	{
		FileStream stream;
		try
		{
#pragma warning disable CA2000 // Ownership passes to the pending segment through the reader.
			stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read | FileShare.Delete, 1, FileOptions.Asynchronous | FileOptions.SequentialScan);
#pragma warning restore CA2000
		}
		catch (IOException)
		{
			return new PendingPayloadSegment(null, null);
		}
		DataStoreObjectStreamReader reader = new DataStoreObjectStreamReader(stream, MaxObjectSize * 2, _keyspaceId, _type, _prefix, segmentId);
#pragma warning disable CA2000 // Ownership passes to PendingPayloadSegment, which disposes the prepared read.
		return new PendingPayloadSegment(reader, reader.PreparePayloadRead(cancellationToken));
#pragma warning restore CA2000
	}

	private sealed class PendingPayloadSegment(DataStoreObjectStreamReader? reader, DataStoreObjectStreamReader.PreparedPayloadRead? prepared) : IAsyncDisposable
	{
		public DataStoreObjectStreamReader.PreparedPayloadRead? Prepared { get; } = prepared;

		public async ValueTask DisposeAsync()
		{
			try
			{
				if (Prepared != null)
				{
					await Prepared.DisposeAsync();
				}
			}
			finally
			{
				if (reader != null)
				{
					await reader.DisposeAsync();
				}
			}
		}
	}

	/// <summary>
	/// Opens a segment and starts reading it, without waiting for the read. A segment that cannot be opened comes back
	/// with no enumerator rather than throwing, so the replay skips it exactly as it did before.
	/// </summary>
	private PendingSegment OpenSegment(DataStoreSegmentId segmentId, string path, int entryBatchSize, CancellationToken cancellationToken)
	{
		// No FileStream buffer: the reader asks for MaxObjectSize * 2 at a time, so an intermediate buffer would copy
		// every byte of the segment through a staging array a fraction of that size for nothing. A size of 1 is how
		// FileStream is told to read straight into the caller's buffer.
		const int BufferSize = 1;
		FileStream fs;

		try
		{
#pragma warning disable CA2000 // ownership passes to the reader, which the PendingSegment disposes
			fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read | FileShare.Delete, BufferSize, FileOptions.Asynchronous | FileOptions.SequentialScan);
#pragma warning restore CA2000
		}
		catch (IOException)
		{
			// if we can not access the file we ignore it as its being written by another instance
			return new PendingSegment(null, null, null);
		}

		DataStoreObjectStreamReader reader = new DataStoreObjectStreamReader(fs, MaxObjectSize * 2, _keyspaceId, _type, _prefix, segmentId, entryBatchSize);
		IAsyncEnumerator<(DataStorePartitionKey Key, byte[] Payload)> entries = reader.GetObjectBuffersAsync(cancellationToken).GetAsyncEnumerator(cancellationToken);

		// Enumerating is what starts the parser, and so the read. Held as a Task rather than a ValueTask because it is
		// awaited later - and, on the abandon path, has to be awaited a second time to observe how it ended.
		Task<bool> firstMove = entries.MoveNextAsync().AsTask();
		return new PendingSegment(reader, entries, firstMove);
	}

	/// <summary>A segment whose reader is open and whose first read is already in flight.</summary>
	private sealed class PendingSegment : IAsyncDisposable
	{
		public PendingSegment(DataStoreObjectStreamReader? reader, IAsyncEnumerator<(DataStorePartitionKey Key, byte[] Payload)>? entries, Task<bool>? firstMove)
		{
			Reader = reader;
			Entries = entries;
			FirstMove = firstMove;
		}

		private DataStoreObjectStreamReader? Reader { get; }

		/// <summary>Null when the segment could not be opened, which the replay treats as a segment to skip.</summary>
		public IAsyncEnumerator<(DataStorePartitionKey Key, byte[] Payload)>? Entries { get; }

		/// <summary>The opening move, already running. Non-null whenever <see cref="Entries"/> is.</summary>
		public Task<bool>? FirstMove { get; }

		public async ValueTask DisposeAsync()
		{
			if (FirstMove != null)
			{
				// An enumerator cannot be disposed with a move still running, so the opening move has to land first.
				// Swallowing here is deliberate: on the path that reaches this without having consumed the segment
				// nobody is waiting on the outcome, and letting it surface later as an unobserved task exception would
				// report a fault against whatever happened to be running then.
				try
				{
					await FirstMove;
				}
				catch (Exception)
				{
					// how a segment we are no longer going to read ended is not interesting
				}
			}

			if (Entries != null)
			{
				await Entries.DisposeAsync();
			}

			if (Reader != null)
			{
				await Reader.DisposeAsync();
			}
		}
	}

	public Task<byte[]?> ReadRecentValueAsync(DataStorePartitionKey key)
	{
		// file system table does not track recent values
		return Task.FromResult<byte[]?>(null);
	}

	public async Task FlushAsync()
	{
		await _flushGate.WaitAsync();
		IDisposable? protection = null;
		try
		{
			DataStoreSegmentId oldSegment;
			try
			{
				_rwLock.EnterWriteLock();
				oldSegment = SegmentId;
				// Pin before rotating: an idle open file can already be older than the retention cutoff.
				protection = ProtectSegment(oldSegment);
				_currentLogWriter?.Flush();
				_currentLogWriter?.Dispose();
				_currentLogWriter = null;
				SegmentId = DataStoreSegmentId.NewId();
			}
			finally
			{
				_rwLock.ExitWriteLock();
			}

			// Appends use the new writer while the old segment uploads.
			await UploadLogSegmentAsync(oldSegment, CancellationToken.None);
		}
		finally
		{
			protection?.Dispose();
			_flushGate.Release();
		}
	}

	/// <summary>Protects a segment before materialization or upload without holding a lock over network I/O.</summary>
	internal IDisposable ProtectSegment(DataStoreSegmentId segmentId) => ProtectFile(segmentId + ".bulk");

	private IDisposable ProtectFile(string name)
	{
		lock (_retentionLock)
		{
			_activeFiles.TryGetValue(name, out int count);
			_activeFiles[name] = count + 1;
			foreach (HashSet<string> protectedFiles in _remoteRetentionSweeps)
			{
				protectedFiles.Add(name);
			}
		}
		return new SegmentProtection(_retentionLock, _activeFiles, name);
	}

	private sealed class SegmentProtection(object sync, Dictionary<string, int> files, string name) : IDisposable
	{
		private int _disposed;

		public void Dispose()
		{
			if (Interlocked.Exchange(ref _disposed, 1) != 0)
			{
				return;
			}
			lock (sync)
			{
				int remaining = files[name] - 1;
				if (remaining == 0)
				{
					files.Remove(name);
				}
				else
				{
					files[name] = remaining;
				}
			}
		}
	}

	/// <summary>Publishes a complete segment after its temporary file has been flushed and closed.</summary>
	internal async Task<bool> WriteStagedSegmentAsync(DataStoreSegmentId segmentId,
		IAsyncEnumerable<(DataStorePartitionKey Key, byte[] Payload)> entries, CancellationToken cancellationToken)
	{
		DirectoryInfo directory = GetStateDirectory();
		string temporaryName = $"{segmentId}.{Guid.NewGuid():N}.tmp";
		string temporaryPath = Path.Combine(directory.FullName, temporaryName);
		using IDisposable segmentProtection = ProtectSegment(segmentId);
		using IDisposable temporaryProtection = ProtectFile(temporaryName);
		Directory.CreateDirectory(directory.FullName);
		try
		{
			bool hasEntries = false;
			await using (FileStream stream = new(temporaryPath, FileMode.CreateNew, FileAccess.Write, FileShare.Read, 4096, FileOptions.Asynchronous))
			{
				new CbObjectStreamHeader().WriteToStream(stream);
				await foreach ((DataStorePartitionKey key, byte[] payload) in entries.WithCancellation(cancellationToken))
				{
					cancellationToken.ThrowIfCancellationRequested();
					FilesystemTableWriter.WriteObjectEntry(stream, key, payload);
					hasEntries = true;
				}
				await stream.FlushAsync(cancellationToken);
			}
			cancellationToken.ThrowIfCancellationRequested();
			if (hasEntries)
			{
				File.Move(temporaryPath, Path.Combine(directory.FullName, segmentId + ".bulk"), overwrite: true);
			}
			return hasEntries;
		}
		finally
		{
			File.Delete(temporaryPath);
		}
	}

	public async Task DownloadLogSegmentAsync(DataStoreSegmentId segmentId, CancellationToken cancellationToken)
	{
		string s = segmentId.ToString() + ".bulk";

		DirectoryInfo stateDirectory = GetStateDirectory();
		if (!stateDirectory.Exists)
		{
			Directory.CreateDirectory(stateDirectory.FullName);
		}

		FileInfo fi = new FileInfo(Path.Combine(stateDirectory.FullName, s));
		string remotePath = _remotePathBase + s;
		if (!await _objectStore.GetFileAsync(_keyspaceId, remotePath, fi, cancellationToken))
		{
			throw new Exception($"Failed to download missing remote file {fi.Name} from location {remotePath}");
		}
	}

	public async Task UploadLogSegmentAsync(DataStoreSegmentId segmentId, CancellationToken cancellationToken)
	{
		using IDisposable protection = ProtectSegment(segmentId);
		string s = segmentId.ToString() + ".bulk";

		DirectoryInfo stateDirectory = GetStateDirectory();
		if (!stateDirectory.Exists)
		{
			Directory.CreateDirectory(stateDirectory.FullName);
		}

		FileInfo fi = new FileInfo(Path.Combine(stateDirectory.FullName, s));

		if (fi.Exists && fi.Length != 0)
		{
			Task deletion;
			lock (_retentionLock)
			{
				deletion = _remoteDeletes.TryGetValue(s, out TaskCompletionSource? pending) ? pending.Task : Task.CompletedTask;
			}
			// A delete already issued for this path must finish before the replacement is uploaded.
			await deletion.WaitAsync(cancellationToken);
			// upload to object store for backup
			await _objectStore.PutFileAsync(_keyspaceId, fi, _remotePathBase + fi.Name, cancellationToken);
		}
	}

	public async Task ReconcileLogEntriesAsync(bool allowUploads = true, CancellationToken cancellationToken = default)
	{
		// list the remote files for this prefix from the object store (one listing for this prefix)
		Dictionary<string, DataStoreFile> knownRemoteFiles = new Dictionary<string, DataStoreFile>(StringComparer.OrdinalIgnoreCase);
		await foreach (DataStoreFile file in _objectStore.EnumerateFilesAsync(_keyspaceId, _remotePathBase, cancellationToken))
		{
			knownRemoteFiles[file.Path] = file;
		}

		List<FileInfo> filesToUpload = new List<FileInfo>();
		List<FileInfo> filesToDownload = new List<FileInfo>();

		DirectoryInfo stateDirectory = GetStateDirectory();

		if (!stateDirectory.Exists)
		{
			Directory.CreateDirectory(stateDirectory.FullName);
		}

		foreach (KeyValuePair<string, DataStoreFile> knownRemoteFile in knownRemoteFiles)
		{
			string remoteFileName = knownRemoteFile.Key;
			long size = knownRemoteFile.Value.Size;

			FileInfo fi = new FileInfo(Path.Combine(stateDirectory.FullName, remoteFileName));
			if (!fi.Exists || fi.Length != size)
			{
				filesToDownload.Add(fi);
			}
		}

		if (stateDirectory.Exists && allowUploads)
		{
			// only segments - a download in progress also lives in here under a temporary name, and uploading that
			// would publish a partial segment to the object store
			IEnumerable<FileInfo> localFiles = stateDirectory.EnumerateFiles("*.bulk");
			if (DataStoreImportReceipt.IsCheckpointPartition(_type, _prefix))
			{
				localFiles = localFiles.ToArray();
			}
			string? latestCheckpoint = LatestCheckpointFile(localFiles.Where(file => file.Length > CbObjectStreamHeader.HeaderSize).Select(file => file.Name));
			foreach (FileInfo localFile in localFiles)
			{
				// skip uploading the log file we are currently writing to
				if (string.Equals(Path.GetFileNameWithoutExtension(localFile.FullName), SegmentId.ToString(), StringComparison.OrdinalIgnoreCase))
				{
					continue;
				}

				// skip empty files
				if (localFile.Length == 0)
				{
					continue;
				}

				// do not upload files which are up for GC as they may have been removed from object store on purpose
				if (!IsLocalFileAlive(localFile.LastWriteTimeUtc) && localFile.Name != latestCheckpoint)
				{
					continue;
				}

				bool shouldUpload = false;
				if (knownRemoteFiles.TryGetValue(localFile.Name, out DataStoreFile? remoteFile))
				{
					// check if the known file size matches what we have, if it does not then schedule it for upload
					FileInfo fi = new FileInfo(Path.Combine(stateDirectory.FullName, localFile.Name));

					if (fi.Length != remoteFile.Size)
					{
						shouldUpload = true;
					}
				}
				else
				{
					// file does not exist on object store
					shouldUpload = true;
				}

				if (shouldUpload)
				{
					filesToUpload.Add(localFile);
				}
			}
		}

		if (filesToDownload.Count != 0 || filesToUpload.Count != 0)
		{
			_logger.LogInformation("Found {CountMissing} missing segments and {CountLocalOnly} local segments for {Prefix} in {Keyspace} of type {Type}. Reconciling differences.", filesToDownload.Count, filesToUpload.Count, _prefix, _keyspaceId, _type);
		}
		using CancellationTokenSource transfers = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
		Task uploadTask = Parallel.ForEachAsync(filesToUpload, transfers.Token, async (fi, token) =>
		{
			await _objectStore.PutFileAsync(_keyspaceId, fi, _remotePathBase + fi.Name, token);
		});

		Task downloadTask = Parallel.ForEachAsync(filesToDownload, transfers.Token, async (fi, token) =>
		{
			string remotePath = _remotePathBase + fi.Name;
			if (!await _objectStore.GetFileAsync(_keyspaceId, remotePath, fi, token))
			{
				token.ThrowIfCancellationRequested();
				// Another pod can collect a listed segment before its download. Check the cutoff now, since
				// the segment may have expired while reconciliation was in progress.
				DataStoreFile remoteFile = knownRemoteFiles[fi.Name];
				if (remoteFile.LastModifiedUtc <= DateTime.UtcNow - _gcSettings.CurrentValue.LastAccessCutoff)
				{
					_logger.LogInformation("Skipping expired remote segment {Type} {Keyspace} {Prefix} {Path} with last modification {LastModifiedUtc} that disappeared during reconciliation", _type, _keyspaceId, _prefix, remotePath, remoteFile.LastModifiedUtc);
					return;
				}
				throw new Exception($"Failed to download missing remote file {fi.Name} from location {remotePath}");
			}
		});

		await Task.WhenAll(CancelSiblingOnFailureAsync(uploadTask), CancelSiblingOnFailureAsync(downloadTask));

		async Task CancelSiblingOnFailureAsync(Task transfer)
		{
			try
			{
				await transfer;
			}
			catch
			{
				await transfers.CancelAsync();
				throw;
			}
		}
	}

	public async Task DropPartitionAsync(CancellationToken cancellationToken)
	{
		// flush any pending writes and stop the writer to drop the current in flight writes
		_currentLogWriter?.Close();

		// drop the local state
		DirectoryInfo stateDirectory = GetStateDirectory();
		if (stateDirectory.Exists)
		{
			stateDirectory.Delete(true);
		}

		// drop the state from the object store
		await _objectStore.DeleteFilesAsync(_keyspaceId, _remotePathBase, cancellationToken);
	}

	// Each checkpoint partition contains one logical key. Keeping its newest completed segment preserves
	// idle/reset cursors without keeping all checkpoint history or renewing ordinary import receipts.
	private string? LatestCheckpointFile(IEnumerable<string> names)
		=> DataStoreImportReceipt.IsCheckpointPartition(_type, _prefix)
			? names.Where(name => name.EndsWith(".bulk", StringComparison.OrdinalIgnoreCase) && !name.Equals(_segmentId + ".bulk", StringComparison.OrdinalIgnoreCase))
				.OrderBy(name => name, StringComparer.Ordinal).LastOrDefault()
			: null;

	public async Task<int> RunGarbageCollectionAsync(CancellationToken cancellationToken)
	{
		// Counted separately, and only the local ones are returned. A segment normally exists in both places, so one
		// counter across both loops would report double in production and the pending rebuild gauge built on it would
		// read twice the real figure. Local is also the semantically right half: the replay reads local segments, so a
		// segment that was never downloaded has no resident state referencing it and owes no rebuild.
		DateTime cutoffUtc = DateTime.UtcNow - _gcSettings.CurrentValue.LastAccessCutoff;
		int countOfDeletedLocalSegments = 0;
		int countOfDeletedRemoteSegments = 0;
		{
			// check the local storage for files to GC
			DirectoryInfo stateDirectory = GetStateDirectory();

			if (stateDirectory.Exists)
			{
				IEnumerable<FileInfo> localFiles = stateDirectory.EnumerateFiles();
				if (DataStoreImportReceipt.IsCheckpointPartition(_type, _prefix))
				{
					localFiles = localFiles.ToArray();
				}
				string? latestCheckpoint = LatestCheckpointFile(localFiles.Where(file => file.Length > CbObjectStreamHeader.HeaderSize).Select(file => file.Name));
				foreach (FileInfo localFile in localFiles)
				{
					cancellationToken.ThrowIfCancellationRequested();
					lock (_retentionLock)
					{
						localFile.Refresh();
						if (!localFile.Exists || localFile.LastWriteTimeUtc > cutoffUtc || localFile.Name == latestCheckpoint ||
							localFile.Name.Equals(_segmentId + ".bulk", StringComparison.OrdinalIgnoreCase) || _activeFiles.ContainsKey(localFile.Name))
						{
							continue;
						}

						_logger.LogInformation("Garbage collected local segment {Type} {Keyspace} {Prefix} {Path} {CreationTimeUtc}", Type, Keyspace, Prefix, localFile.Name, localFile.LastWriteTimeUtc);
						localFile.Delete();
						if (localFile.Name.EndsWith(".bulk", StringComparison.OrdinalIgnoreCase))
						{
							countOfDeletedLocalSegments++;
						}
					}
				}
			}
		}

		{
			// check the object store for files to GC
			// check out of date files in the object store and trigger clean up of them
			HashSet<string> protectedFiles;
			lock (_retentionLock)
			{
				// Keep uploads protected until this listing ends, even if the upload finishes first.
				protectedFiles = new HashSet<string>(_activeFiles.Keys, StringComparer.OrdinalIgnoreCase);
				_remoteRetentionSweeps.Add(protectedFiles);
			}
			try
			{
				IAsyncEnumerable<DataStoreFile> remoteFiles = _objectStore.EnumerateFilesAsync(_keyspaceId, _remotePathBase, cancellationToken);
				if (DataStoreImportReceipt.IsCheckpointPartition(_type, _prefix))
				{
					List<DataStoreFile> checkpoints = await remoteFiles.ToListAsync(cancellationToken);
					string? latestCheckpoint = LatestCheckpointFile(checkpoints.Where(file => file.Size > CbObjectStreamHeader.HeaderSize).Select(file => file.Path));
					if (latestCheckpoint != null)
					{
						lock (_retentionLock)
						{
							protectedFiles.Add(latestCheckpoint);
						}
					}
					remoteFiles = checkpoints.ToAsyncEnumerable();
				}
				await foreach (DataStoreFile file in remoteFiles)
				{
					cancellationToken.ThrowIfCancellationRequested();
					if (file.LastModifiedUtc > cutoffUtc)
					{
						continue;
					}
					TaskCompletionSource deletion;
					lock (_retentionLock)
					{
						if (protectedFiles.Contains(file.Path) || file.Path.Equals(_segmentId + ".bulk", StringComparison.OrdinalIgnoreCase) ||
							_remoteDeletes.ContainsKey(file.Path))
						{
							continue;
						}
						deletion = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
						_remoteDeletes.Add(file.Path, deletion);
					}
					try
					{
						_logger.LogInformation("Garbage collected object store segment {Type} {Keyspace} {Prefix} {Path} {CreationTimeUtc}", Type, Keyspace, Prefix, file.Path, file.LastModifiedUtc);
						await _objectStore.DeleteFilesAsync(_keyspaceId, _remotePathBase + file.Path, cancellationToken);
						Interlocked.Increment(ref countOfDeletedRemoteSegments);
					}
					finally
					{
						lock (_retentionLock)
						{
							_remoteDeletes.Remove(file.Path);
							deletion.SetResult();
						}
					}
				}
			}
			finally
			{
				lock (_retentionLock)
				{
					_remoteRetentionSweeps.Remove(protectedFiles);
				}
			}
		}

		if (countOfDeletedLocalSegments != 0 || countOfDeletedRemoteSegments != 0)
		{
			_logger.LogInformation("Garbage collect ran on table {Type} {Keyspace} {Prefix} and removed {Count} segments locally and {RemoteCount} from the object store", Type, Keyspace, Prefix, countOfDeletedLocalSegments, countOfDeletedRemoteSegments);
		}

		return countOfDeletedLocalSegments;
	}

	public TableType Type => _type;

	public KeyspaceId Keyspace => _keyspaceId;
	public string Prefix => _prefix;
	public bool ReadRecentValueSupported { get; } = false;
	public DataStoreSegmentId SegmentId
	{
		get
		{
			lock (_retentionLock)
			{
				return _segmentId;
			}
		}
		set
		{
			lock (_retentionLock)
			{
				_segmentId = value;
			}
		}
	}

	private bool IsLocalFileAlive(DateTime lastAccessTimeUtc)
	{
		if (lastAccessTimeUtc > DateTime.UtcNow.AddDays(-1 * _gcSettings.CurrentValue.LastAccessCutoff.TotalDays))
		{
			return true;
		}

		return false;
	}

	public static IEnumerable<KeyspaceId> GetKeyspaces(IOptionsMonitor<DataStoreSettings> settings, TableType type)
	{
		DirectoryInfo di = new DirectoryInfo(Path.Combine(GetRootDir(settings), type.ToString()));

		if (!di.Exists)
		{
			yield break;
		}

		foreach (DirectoryInfo d in di.EnumerateDirectories())
		{
			yield return new KeyspaceId(d.Name);
		}
	}

	public static IEnumerable<(KeyspaceId, string)> EnumeratePrefixes(IOptionsMonitor<DataStoreSettings> settings, TableType type, CancellationToken cancellationToken)
	{
		foreach (KeyspaceId ns in GetKeyspaces(settings, type))
		{
			if (cancellationToken.IsCancellationRequested)
			{
				yield break;
			}

			foreach (DirectoryInfo prefixDirectory in new DirectoryInfo(Path.Combine(GetRootDir(settings), type.ToString(), ns.ToString())).EnumerateDirectories())
			{
				if (cancellationToken.IsCancellationRequested)
				{
					yield break;
				}

				yield return (ns, prefixDirectory.Name);
			}
		}
	}
}

internal class FilesystemTableWriter : IDisposable
{
	private FileStream? _currentLogWriter;
	private readonly DataStoreSegmentId _segmentId;
	private readonly DirectoryInfo _baseDirectory;

	public FilesystemTableWriter(DirectoryInfo baseDirectory, DataStoreSegmentId segmentId)
	{
		_baseDirectory = baseDirectory;
		_segmentId = segmentId;
	}

	public void Dispose()
	{
		_currentLogWriter?.Dispose();
	}

	private FileStream GetLogFileStream()
	{
		if (_currentLogWriter != null)
		{
			return _currentLogWriter;
		}

		FileInfo currentLogFile = new FileInfo(Path.Combine(_baseDirectory.FullName, _segmentId.ToString() + ".bulk"));

		if (!currentLogFile.Directory!.Exists)
		{
			Directory.CreateDirectory(currentLogFile.Directory.FullName);
		}
		_currentLogWriter = currentLogFile.Open(FileMode.Create, FileAccess.Write, FileShare.Read);
		CbObjectStreamHeader header = new CbObjectStreamHeader();
		header.WriteToStream(_currentLogWriter);
		return _currentLogWriter;
	}

	public void Insert(DataStorePartitionKey key, byte[] data, bool forceFlush = true)
	{
		FileStream logWriter = GetLogFileStream();

		WriteObjectEntry(logWriter, key, data);
		// TODO: It is slow to flush on every insert but if we do not there is risk of data loss...
#pragma warning disable CA1849
		if (forceFlush)
		{
			logWriter.Flush();
		}
#pragma warning restore CA1849
		//IndexEntry index = new IndexEntry(key, (uint)data.Length, offset);

		// TODO: Write index to index file
	}

	internal static void WriteObjectEntry(Stream s, DataStorePartitionKey key, byte[] data)
	{
		using BinaryWriter bw = new BinaryWriter(s, Encoding.ASCII, leaveOpen: true);
		Span<byte> keyBytes = stackalloc byte[DataStorePartitionKey.Length];
		key.CopyTo(keyBytes);
		bw.Write(keyBytes);
		bw.Write(data.Length);
		bw.Write(data);
	}

	/*[StructLayout(LayoutKind.Explicit)]
	internal record struct IndexEntry
	{
		// 32 byte record
		// 20 byte key
		[FieldOffset(0)] private uint _keyA;
		[FieldOffset(4)] private ulong _keyB;
		[FieldOffset(12)] private ulong _keyC;
		// 4 byte length
		[FieldOffset(20)] private uint _length;
		// 8 byte offset
		[FieldOffset(24)] private ulong _offset;

		public IndexEntry(DataStorePartitionKey key, uint length, ulong offset)
		{
			byte[] keyBytes = key.Bytes;
			Debug.Assert(keyBytes.Length == 20);
			_keyA = BitConverter.ToUInt32(keyBytes.AsSpan(0, 4));
			_keyB = BitConverter.ToUInt64(keyBytes.AsSpan(4, 8));
			_keyC = BitConverter.ToUInt64(keyBytes.AsSpan(12, 8));
			_length = length;
			_offset = offset;
		}

		public uint Length => _length;

		public ulong Offset => _offset;
	}*/

	public void Flush()
	{
		if (_currentLogWriter == null || _currentLogWriter.Position == 0L)
		{
			// nothing written to this log yet so no need to flush it
			return;
		}

		_currentLogWriter.Dispose();
		_currentLogWriter = null;
	}

	public void Close()
	{
		_currentLogWriter?.Close();
		_currentLogWriter?.Dispose();
		_currentLogWriter = null;
	}
}
