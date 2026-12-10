// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics.CodeAnalysis;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using EpicGames.Core;

namespace EpicGames.ParallelZip.Tests;

/// <summary>
/// Covers what the pipeline does when something goes wrong partway through, which is where the ordering between
/// recording a failure, waking the writer and releasing file handles actually matters.
/// </summary>
[SuppressMessage("Interoperability", "CA1416:Validate platform compatibility", Justification = "Byte range locking is only used to force a read failure, and the tests that use it run on Windows alone")]
[TestClass]
public class ZipCompressionPipelineTests
{
	[TestInitialize]
	public void Setup()
	{
		_tempDir = new DirectoryReference(Path.Combine(Path.GetTempPath(), $"ZipCompressionPipelineTests-{Guid.NewGuid():N}"));
		_sourceDir = DirectoryReference.Combine(_tempDir, "Source");
		_zipFile = FileReference.Combine(_tempDir, "Test.zip");
		DirectoryReference.CreateDirectory(_sourceDir);
	}

	[TestCleanup]
	public void Cleanup()
	{
		if (DirectoryReference.Exists(_tempDir))
		{
			FileUtils.ForceDeleteDirectory(_tempDir);
		}
	}

	/// <summary>
	/// A worker that cannot read its block has to abort the whole archive and surface the original exception, rather than
	/// a cancellation or a false success.
	/// </summary>
	/// <remarks>
	/// The failure is reported through the writer's own <c>AcquireAsync</c> for the failed block, which checks for a
	/// recorded failure after every wait. That holds for the archive's final block as much as any other, since the writer
	/// acquires that one too, and this test places the failure there deliberately to cover the boundary.
	///
	/// What it does not cover is the ordering that makes the report correct under an adversarial interleaving. A writer
	/// that woke on a published slot before the worker had recorded its failure would emit whatever that slot still held
	/// from the block that used it last. The pipeline guards against that by recording the failure ahead of releasing the
	/// slot, and keeps a further check after the writer's loop, but neither guard is reachable from a test: the window is
	/// the gap between two adjacent statements. Mutation testing confirms this test still passes with either guard
	/// removed, and with both. Read a green result here as evidence that failures propagate, not that the race is handled.
	/// </remarks>
	[TestMethod]
	public async Task WorkerFailureAbortsAndReportsTheOriginalErrorAsync()
	{
		if (!OperatingSystem.IsWindows())
		{
			Assert.Inconclusive(ByteRangeLockingIsWindowsOnly);
			return;
		}

		List<FileReference> files = [];
		for (int idx = 0; idx < 8; idx++)
		{
			files.Add(WriteSourceFile($"File{idx}.bin", 256 * 1024, idx));
		}

		// The file still opens; only reads of the locked range fail, which puts the failure inside a worker rather than at
		// open time. The range is the last 64KB of the last entry, so it is the archive's final block that fails and its
		// three preceding blocks compress normally. Locking the whole file instead would fail its first block too, and the
		// failure would be reported from there, leaving the boundary case untested.
		using FileStream locked = new(files[^1].FullName, FileMode.Open, FileAccess.Read, FileShare.ReadWrite);
		locked.Lock(192 * 1024, 64 * 1024);

		AggregateException error = await Assert.ThrowsExactlyAsync<AggregateException>(
			async () => await ParallelZipWriter.CreateAsync(_zipFile, EntriesFor([.. files]), new ParallelZipOptions(ChunkSize: 64 * 1024, MaxWorkers: 4)));

		Assert.IsInstanceOfType<IOException>(error.InnerException, $"Expected the worker's own error, got {error.InnerException}");
		AssertNoArchiveWasLeftBehind();
	}

	/// <summary>
	/// The same failure must not leave the input files open, or a caller that wants to delete or rewrite them afterwards
	/// is blocked until the process exits.
	/// </summary>
	[TestMethod]
	public async Task InputFilesAreClosedAfterAFailureAsync()
	{
		if (!OperatingSystem.IsWindows())
		{
			Assert.Inconclusive(ByteRangeLockingIsWindowsOnly);
			return;
		}

		List<FileReference> files = [];
		for (int idx = 0; idx < 8; idx++)
		{
			files.Add(WriteSourceFile($"File{idx}.bin", 256 * 1024, idx));
		}

		using (FileStream locked = new(files[^1].FullName, FileMode.Open, FileAccess.Read, FileShare.ReadWrite))
		{
			locked.Lock(0, 256 * 1024);

			await Assert.ThrowsExactlyAsync<AggregateException>(
				async () => await ParallelZipWriter.CreateAsync(_zipFile, EntriesFor([.. files]), new ParallelZipOptions(ChunkSize: 64 * 1024, MaxWorkers: 4)));
		}

		AssertSourcesAreClosed(files);
	}

	/// <summary>
	/// Cancelling once the pipeline is running has to stop it and release every handle. A queue depth above one is the
	/// case that matters: blocks can then be sitting in the queue unclaimed when the workers stop, and nothing else will
	/// ever drop their reference to the file.
	/// </summary>
	[TestMethod]
	public async Task CancellationInFlightReleasesQueuedWorkAsync()
	{
		List<FileReference> files = [];
		for (int idx = 0; idx < 200; idx++)
		{
			files.Add(WriteSourceFile($"File{idx:000}.bin", 256 * 1024, idx));
		}

		// One worker against a queue three deep guarantees the state this test is about: the reader fills slots far faster
		// than a single worker drains them, so blocks are certainly sitting unclaimed when cancellation lands. The sources
		// are random bytes and the level is the slowest one, which stretches the window to cancel in from milliseconds to
		// most of a second.
		List<ParallelZipEntry> entries = [.. files.Select(x =>
			new ParallelZipEntry(x, x.MakeRelativeTo(_sourceDir).Replace(Path.DirectorySeparatorChar, '/'), 0, CompressionLevel.SmallestSize))];
		ParallelZipOptions options = new(ChunkSize: 64 * 1024, MaxWorkers: 1, QueueDepth: 3);

		using CancellationTokenSource cancellationSource = new();

		// Waiting for the output file rules out cancelling before the pipeline starts, which a bare timer could not: the
		// file is created immediately before Start, so by then BuildPlans, the first call JIT and the thread creation are
		// all behind us and only the queue needs time to fill. Checking for the file cannot disturb the run, because it
		// reads directory metadata rather than opening anything.
		Task cancelOnceDispatching = Task.Run(async () =>
		{
			while (!FileReference.Exists(_zipFile))
			{
				await Task.Delay(1);
			}

			await Task.Delay(50);
			await cancellationSource.CancelAsync();
		});

		await Assert.ThrowsAsync<OperationCanceledException>(
			async () => await ParallelZipWriter.CreateAsync(_zipFile, entries, options, cancellationSource.Token));

		await cancelOnceDispatching;

		AssertSourcesAreClosed(files);
	}

	/// <summary>
	/// Cancelling before the call is a distinct path from cancelling during it: the reader and the workers are cancelled
	/// before their first checkpoint, so nothing is ever queued.
	/// </summary>
	[TestMethod]
	public async Task CancellationBeforeStartingThrowsAsync()
	{
		List<ParallelZipEntry> entries = EntriesFor(WriteSourceFile("File.bin", 256 * 1024, 1));

		using CancellationTokenSource cancellationSource = new();
		await cancellationSource.CancelAsync();

		// Not ThrowsExactly: the concrete type is TaskCanceledException, which derives from this.
		await Assert.ThrowsAsync<OperationCanceledException>(
			async () => await ParallelZipWriter.CreateAsync(_zipFile, entries, new ParallelZipOptions(ChunkSize: 64 * 1024, MaxWorkers: 4), cancellationSource.Token));

		AssertNoArchiveWasLeftBehind();
	}

	/// <summary>
	/// A cancelled write must take its half finished archive with it. Anything already on disk at that point is a run of
	/// local headers with no central directory after them, which no reader will open, and the archive that used to be at
	/// the path was deleted before the write began, so leaving it would hand the caller rubbish in place of their file.
	/// </summary>
	[TestMethod]
	public async Task CancellationDeletesThePartialArchiveAsync()
	{
		List<FileReference> files = [];
		for (int idx = 0; idx < 200; idx++)
		{
			files.Add(WriteSourceFile($"File{idx:000}.bin", 256 * 1024, idx));
		}

		using CancellationTokenSource cancellationSource = new();

		// Cancelling on a timer would leave it open whether the output had been created by the time it fired, and this
		// test is vacuous unless it had been. Waiting for the file to appear is what makes the cancellation land after
		// the writer has something on disk to clean up.
		Task cancelOnceTheOutputExists = Task.Run(async () =>
		{
			while (!FileReference.Exists(_zipFile))
			{
				await Task.Delay(1);
			}
			await cancellationSource.CancelAsync();
		});

		await Assert.ThrowsAsync<OperationCanceledException>(
			async () => await ParallelZipWriter.CreateAsync(_zipFile, EntriesFor([.. files]), new ParallelZipOptions(ChunkSize: 64 * 1024, MaxWorkers: 4, QueueDepth: 3), cancellationSource.Token));

		await cancelOnceTheOutputExists;

		AssertNoArchiveWasLeftBehind();
	}

	/// <summary>
	/// A ring with one slot per worker and no spare is the tightest the handshake gets, and a single worker removes all
	/// overlap between reading, compressing and writing.
	/// </summary>
	[TestMethod]
	public async Task SingleWorkerAndSingleSlotStillProducesAValidArchiveAsync()
	{
		List<FileReference> files = [];
		for (int idx = 0; idx < 12; idx++)
		{
			files.Add(WriteSourceFile($"File{idx}.bin", idx == 0 ? 0 : idx * 40_000, idx));
		}

		List<ParallelZipEntry> entries = EntriesFor([.. files]);
		await ParallelZipWriter.CreateAsync(_zipFile, entries, new ParallelZipOptions(ChunkSize: 64 * 1024, MaxWorkers: 1, QueueDepth: 1));

		using ZipArchive archive = await ZipFile.OpenReadAsync(_zipFile.FullName, default);
		Assert.AreEqual(entries.Count, archive.Entries.Count);
		for (int idx = 0; idx < entries.Count; idx++)
		{
			ZipArchiveEntry actual = archive.Entries[idx];
			Assert.AreEqual(entries[idx].Name, actual.FullName);

			// Decompressed, not just described. Name and Length both come from the central directory, which the writer
			// fills in from a stat taken before any compression happened, so they agree with the source whatever the
			// handshake did to the payload in between.
			using MemoryStream decompressed = new();
			await using (Stream stream = await actual.OpenAsync(default))
			{
				await stream.CopyToAsync(decompressed);
			}

			CollectionAssert.AreEqual(await FileReference.ReadAllBytesAsync(files[idx]), decompressed.ToArray(), $"Contents of {entries[idx].Name}");
		}
	}

	/// <summary>
	/// Why the two failure-injection tests below only run on Windows. Only Windows gives a byte range lock that can make
	/// a read fail: <see cref="FileStream.Lock"/> maps to LockFileEx, whose locks are mandatory and per handle, so the
	/// pipeline's own handle is refused. On Linux the same call maps to an fcntl record lock, which is advisory and owned
	/// by the process rather than the handle, so the pipeline reads the range happily and no failure is injected at all.
	/// On macOS the call is not supported and throws.
	/// </summary>
	private const string ByteRangeLockingIsWindowsOnly =
		"Byte range locking, which this test uses to make one block unreadable, only blocks a read on Windows";

	private DirectoryReference _tempDir = null!;
	private DirectoryReference _sourceDir = null!;
	private FileReference _zipFile = null!;

	private FileReference WriteSourceFile(string name, int length, int seed)
	{
		FileReference file = FileReference.Combine(_sourceDir, name);
		DirectoryReference.CreateDirectory(file.Directory);

		byte[] data = new byte[length];
		new Random(seed).NextBytes(data);
		FileReference.WriteAllBytes(file, data);
		return file;
	}

	private List<ParallelZipEntry> EntriesFor(params FileReference[] files)
		=> [.. files.Select(x => new ParallelZipEntry(x, x.MakeRelativeTo(_sourceDir).Replace(Path.DirectorySeparatorChar, '/')))];

	/// <summary>
	/// An archive is only ever complete or absent. A write that did not finish has no central directory, so anything
	/// surviving at the output path is unreadable by definition.
	/// </summary>
	private void AssertNoArchiveWasLeftBehind()
		=> Assert.IsFalse(FileReference.Exists(_zipFile), "An abandoned write left an incomplete archive behind");

	/// <summary>
	/// Opening each source for exclusive write fails if the pipeline still holds a handle to it.
	/// </summary>
	private static void AssertSourcesAreClosed(IEnumerable<FileReference> files)
	{
		System.Diagnostics.Stopwatch timer = System.Diagnostics.Stopwatch.StartNew();
		for (; ; )
		{
			List<string> open = [];
			foreach (FileReference file in files)
			{
				try
				{
					using FileStream stream = new(file.FullName, FileMode.Open, FileAccess.ReadWrite, FileShare.None);
				}
				catch (IOException)
				{
					open.Add(file.GetFileName());
				}
			}

			if (open.Count == 0)
			{
				return;
			}

			if (timer.Elapsed > TimeSpan.FromSeconds(3))
			{
				Assert.Fail($"{open.Count} source file(s) still open 3s after the pipeline stopped: {String.Join(", ", open.Take(5))}");
			}

			Thread.Sleep(50);
		}
	}
}
