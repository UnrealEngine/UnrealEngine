// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.Diagnostics;
using System.Diagnostics.Metrics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Runtime.ExceptionServices;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common;
using Jupiter.Common.Implementation;
using Jupiter.Implementation;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry.Trace;

namespace Jupiter.Tests.Unit
{
	[TestClass]
	public class FilesystemUsageTests
	{
		private static readonly TimeSpan s_testTimeout = TimeSpan.FromSeconds(10);
		private static readonly NamespaceId s_namespace = new NamespaceId("accounting");
		private static readonly BlobId s_blob = new BlobId("0123456789012345678901234567890123456789");

		[TestMethod]
		public void TrackerReportsSuppliedBaselinesWithoutFilesystemConfiguration()
		{
			using Meter meter = new Meter("FilesystemUsageReportingTest");
			FilesystemUsageTracker tracker = CreateTracker(FilesystemUsageTrackingMode.Observe, meter);
			Assert.IsFalse(tracker.GetUsage(s_namespace).HasCompleteBaseline);
			FilesystemUsageTracker.NamespaceAccountingState usage = tracker.RegisterNamespace(s_namespace, knownEmpty: false);
			usage.Record(0, -17);
			// Repeated registration must not overwrite reports with a later baseline assumption.
			Assert.AreSame(usage, tracker.RegisterNamespace(s_namespace, knownEmpty: true));
			Assert.AreEqual(-17L, tracker.GetUsage(s_namespace).EstimatedBytes);
			Assert.IsFalse(tracker.GetUsage(s_namespace).HasCompleteBaseline);
			usage.Reset(knownEmpty: true);
			usage.Record(0, 29);
			Assert.AreEqual(29L, tracker.GetUsage(s_namespace).EstimatedBytes);
			Assert.IsTrue(tracker.GetUsage(s_namespace).HasCompleteBaseline);
		}

		[TestMethod]
		public void NamespaceRegistrationDoesNotAllocateDenseLeafArrays()
		{
			using Meter meter = new Meter("FilesystemUsageMemoryTest");
			FilesystemUsageTracker tracker = CreateTracker(FilesystemUsageTrackingMode.Observe, meter);
			long before = GC.GetAllocatedBytesForCurrentThread();
			for (int index = 0; index < 128; index++)
			{
				tracker.RegisterNamespace(new NamespaceId("missing-" + index.ToString(CultureInfo.InvariantCulture)), knownEmpty: true);
			}
			long allocated = GC.GetAllocatedBytesForCurrentThread() - before;
			Assert.IsTrue(allocated < 1024 * 1024, $"Registering 128 empty namespaces allocated {allocated} bytes.");
		}

		[TestMethod]
		[Timeout(60000)]
		public void ConcurrentUncertaintyReportsCountEachLeafOnce()
		{
			using Meter meter = new Meter("FilesystemUsageCoverageTest");
			FilesystemUsageTracker tracker = CreateTracker(FilesystemUsageTrackingMode.Observe, meter);
			FilesystemUsageTracker.NamespaceAccountingState usage = tracker.RegisterNamespace(s_namespace, knownEmpty: true);
			Parallel.For(0, 1024, index => usage.MarkUncertain(index % 128));
			Assert.AreEqual(1d - 128d / FilesystemUsageTracker.LeafCount, usage.Coverage);
			usage.Reset(knownEmpty: true);
			Assert.AreEqual(1d, usage.Coverage);
			usage.MarkUncertain(127);
			Assert.AreEqual(1d - 1d / FilesystemUsageTracker.LeafCount, usage.Coverage);
			usage.Reset(knownEmpty: false);
			usage.MarkUncertain(128);
			Assert.AreEqual(0d, usage.Coverage);
		}

		[TestMethod]
		public async Task StoreOwnsRootSelectionAcrossSettingsReloadAsync()
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			string replacementRoot = fixture.Root + "-replacement";
			fixture.Settings.RootDir = replacementRoot;
			await fixture.Store.PutObjectAsync(s_namespace, new byte[17], s_blob);
			Assert.IsTrue(FileSystemStore.GetFilesystemPath(fixture.Root, s_namespace, s_blob).Exists);
			Assert.AreEqual(Path.Combine(fixture.Root, s_namespace.ToString()), fixture.Backend.GetFilesystemPath(s_namespace).FullName);
			Assert.IsFalse(Directory.Exists(replacementRoot));
			Assert.AreEqual(17L, fixture.Usage.EstimatedBytes);
		}

		[TestMethod]
		public async Task CountsOnlyCommittedBytesAndSuccessfulDeletesAsync()
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			await fixture.Store.PutObjectAsync(s_namespace, new byte[17], s_blob);
			Assert.AreEqual(17L, fixture.Usage.EstimatedBytes);
			Assert.IsTrue(fixture.Usage.HasCompleteBaseline);
			await fixture.Store.PutObjectAsync(s_namespace, new byte[23], s_blob);
			Assert.AreEqual(17L, fixture.Usage.EstimatedBytes);
			await fixture.Store.DeleteObjectAsync(s_namespace, s_blob);
			await fixture.Store.DeleteObjectAsync(s_namespace, s_blob);
			Assert.AreEqual(0L, fixture.Usage.EstimatedBytes);
			Assert.AreEqual(0L, await fixture.Store.CalculateDiskSpaceUsedAsync());
		}

		[TestMethod]
		[DataRow(LastAccessTrackingFlags.DoTracking)]
		[DataRow(LastAccessTrackingFlags.SkipTracking)]
		[Timeout(60000)]
		public async Task ReadsProceedDuringNamespaceCleanupAsync(LastAccessTrackingFlags flags)
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			await fixture.Store.PutObjectAsync(s_namespace, new byte[17], s_blob);
			string path = FileSystemStore.GetFilesystemPath(s_blob);
			TaskCompletionSource deletionStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			using ManualResetEventSlim resumeDeletion = new ManualResetEventSlim();
			Task deletion = Task.Run(() => fixture.Backend.DeleteNamespace(() =>
			{
				deletionStarted.SetResult();
				Assert.IsTrue(resumeDeletion.Wait(s_testTimeout));
				Directory.Delete(Path.Combine(fixture.Root, s_namespace.ToString()), true);
			}, CancellationToken.None));
			Task read = Task.CompletedTask;
			try
			{
				await deletionStarted.Task.WaitAsync(TimeSpan.FromSeconds(10));
				read = Task.Run(async () =>
				{
					await using BlobContents? contents = await fixture.Backend.TryReadAsync(path, flags);
					Assert.IsNotNull(contents);
					await using MemoryStream received = new MemoryStream();
					await contents.Stream.CopyToAsync(received);
					Assert.AreEqual(17L, received.Length);
				});
				await read.WaitAsync(TimeSpan.FromSeconds(10));
			}
			finally
			{
				resumeDeletion.Set();
				await Task.WhenAll(deletion, read).WaitAsync(s_testTimeout);
			}
			await using BlobContents? missing = await fixture.Backend.TryReadAsync(path, flags);
			Assert.IsNull(missing);
			Assert.AreEqual(0L, fixture.Usage.EstimatedBytes);
		}

		[TestMethod]
		[Timeout(60000)]
		public async Task ConcurrentDuplicatePublicationCountsOnceAsync()
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			await using PausedStream first = new PausedStream(new byte[17]);
			await using PausedStream second = new PausedStream(new byte[23]);
			Task firstWrite = fixture.Store.PutObjectAsync(s_namespace, first, s_blob);
			Task secondWrite = fixture.Store.PutObjectAsync(s_namespace, second, s_blob);
			try
			{
				await Task.WhenAll(first.Copied.Task, second.Copied.Task).WaitAsync(TimeSpan.FromSeconds(10));
				Assert.AreEqual(0L, fixture.Usage.EstimatedBytes);
				first.Resume.SetResult();
				await firstWrite.WaitAsync(s_testTimeout);
				second.Resume.SetResult();
				await secondWrite.WaitAsync(s_testTimeout);
				Assert.AreEqual(17L, fixture.Usage.EstimatedBytes);
				Assert.AreEqual(17L, await fixture.Store.CalculateDiskSpaceUsedAsync());
				Assert.AreEqual(1, Directory.EnumerateFiles(fixture.Root, "*", SearchOption.AllDirectories).Count(path => path != Path.Combine(fixture.Root, FileSystemStore.UsageIdentityFilename)));
			}
			finally
			{
				first.Resume.TrySetResult();
				second.Resume.TrySetResult();
				await Task.WhenAll(firstWrite, secondWrite).WaitAsync(s_testTimeout);
			}
		}

		[TestMethod]
		[Timeout(60000)]
		public async Task ConcurrentPublicationAndDeletionMatchCommittedFilesAsync()
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			TaskCompletionSource start = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			Task[] operations = Enumerable.Range(0, 128).Select(index => Task.Run(async () =>
			{
				await start.Task;
				BlobId blob = new BlobId((index % 32).ToString("x4", CultureInfo.InvariantCulture) + new string('0', 36));
				await fixture.Store.PutObjectAsync(s_namespace, new byte[index + 1], blob);
				if (index % 3 == 0)
				{
					await fixture.Store.DeleteObjectAsync(s_namespace, blob);
				}
			})).ToArray();
			start.SetResult();
			await Task.WhenAll(operations).WaitAsync(s_testTimeout);
			Assert.AreEqual(await fixture.Store.CalculateDiskSpaceUsedAsync(), fixture.Usage.EstimatedBytes);
			Assert.IsTrue(fixture.Usage.HasCompleteBaseline);
		}

		[TestMethod]
		public async Task BufferedReplacementAccountsActualLengthAndOpensReaderAsync()
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			await fixture.Store.PutObjectAsync(s_namespace, new byte[17], s_blob);
			using FilesystemBufferedPayload payload = await fixture.CreatePayloadAsync(new byte[29]);
			Assert.AreEqual(17L, fixture.Usage.EstimatedBytes, "Staging outside the blob cache must not count.");
			await using BlobContents contents = await fixture.Store.MoveBufferedPayloadAndOpenAsync(s_namespace, s_blob, payload, CancellationToken.None);
			Assert.AreEqual(29L, contents.Length);
			Assert.AreEqual(29L, fixture.Usage.EstimatedBytes);
			Assert.IsFalse(File.Exists(payload.TempFile.FullName));
			Assert.AreEqual(FileSystemStore.GetFilesystemPath(fixture.Root, s_namespace, s_blob).FullName, contents.AbsolutePath);
			Assert.AreEqual($"{s_namespace}/{FileSystemStore.GetFilesystemPath(s_blob)}", contents.LocalPath);
			// The move-to-open handoff refreshes age, so a stale eviction candidate is rejected.
			Assert.IsNull(fixture.Backend.DeleteIfOlder(FileSystemStore.GetFilesystemPath(s_blob), DateTime.Now.AddDays(-1), CancellationToken.None));
			await using MemoryStream received = new MemoryStream();
			await contents.Stream.CopyToAsync(received);
			Assert.AreEqual(29L, received.Length);
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task BufferedReplacementWhileReadingAccountsThePublishedFileAsync(bool openContents)
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			await fixture.Store.PutObjectAsync(s_namespace, new byte[17], s_blob);
			await using BlobContents original = await fixture.Store.GetObjectAsync(s_namespace, s_blob, LastAccessTrackingFlags.DoTracking);
			using FilesystemBufferedPayload payload = await fixture.CreatePayloadAsync(new byte[29]);
			long expected = OperatingSystem.IsWindows() ? 17 : 29;
			if (openContents)
			{
				await using BlobContents published = await fixture.Store.MoveBufferedPayloadAndOpenAsync(s_namespace, s_blob, payload, CancellationToken.None);
				await using MemoryStream publishedBytes = new MemoryStream();
				await published.Stream.CopyToAsync(publishedBytes);
				Assert.AreEqual(expected, published.Length);
				Assert.AreEqual(expected, publishedBytes.Length);
			}
			else
			{
				await fixture.Store.MoveBufferedPayloadAsync(s_namespace, s_blob, payload, CancellationToken.None);
			}
			Assert.AreEqual(expected, fixture.Usage.EstimatedBytes);
			Assert.AreEqual(expected, await fixture.Store.CalculateDiskSpaceUsedAsync());
			Assert.IsFalse(File.Exists(payload.TempFile.FullName));
			Assert.AreEqual(1, Directory.EnumerateFiles(Path.Combine(fixture.Root, s_namespace.ToString()), "*", SearchOption.AllDirectories).Count());
			await using MemoryStream originalBytes = new MemoryStream();
			await original.Stream.CopyToAsync(originalBytes);
			Assert.AreEqual(17L, originalBytes.Length);
		}

		[TestMethod]
		public async Task BufferedMoveAcrossVolumesPublishesOnlyCompletedContentAsync()
		{
			if (!OperatingSystem.IsLinux() || !Directory.Exists("/dev/shm"))
			{
				Assert.Inconclusive("Requires the Linux shared-memory filesystem for a separate staging volume.");
			}
			await using Fixture fixture = await Fixture.CreateAsync();
			string staging = Path.Combine("/dev/shm", "FilesystemUsageTests-" + Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(staging);
			try
			{
				Directory.CreateDirectory(fixture.Root);
				ProcessStartInfo deviceCheck = new ProcessStartInfo("stat") { RedirectStandardOutput = true };
				deviceCheck.ArgumentList.Add("-c");
				deviceCheck.ArgumentList.Add("%d");
				deviceCheck.ArgumentList.Add("--");
				deviceCheck.ArgumentList.Add(fixture.Root);
				deviceCheck.ArgumentList.Add(staging);
				using Process process = new Process { StartInfo = deviceCheck };
				Assert.IsTrue(process.Start());
				string output = await process.StandardOutput.ReadToEndAsync().WaitAsync(s_testTimeout);
				await process.WaitForExitAsync().WaitAsync(s_testTimeout);
				Assert.AreEqual(0, process.ExitCode);
				string[] devices = output.Split('\n', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
				Assert.AreEqual(2, devices.Length);
				if (devices[0] == devices[1])
				{
					Assert.Inconclusive("Staging and cache paths are on the same filesystem.");
				}
				byte[] bytes = new byte[4096];
				Array.Fill(bytes, (byte)37);
				using FilesystemBufferedPayloadWriter writer = FilesystemBufferedPayloadWriter.Create(staging, "test");
				await using (Stream stream = writer.GetWritableStream())
				{
					await stream.WriteAsync(bytes);
				}
				using FilesystemBufferedPayload payload = writer.Done();
				Assert.AreEqual(0L, fixture.Usage.EstimatedBytes);
				await using BlobContents contents = await fixture.Store.MoveBufferedPayloadAndOpenAsync(s_namespace, s_blob, payload, CancellationToken.None);
				await using MemoryStream received = new MemoryStream();
				await contents.Stream.CopyToAsync(received);
				CollectionAssert.AreEqual(bytes, received.ToArray());
				Assert.AreEqual(bytes.LongLength, fixture.Usage.EstimatedBytes);
				Assert.IsFalse(File.Exists(payload.TempFile.FullName));
				Assert.AreEqual(1, Directory.EnumerateFiles(fixture.Root, "*", SearchOption.AllDirectories).Count(path => path != Path.Combine(fixture.Root, FileSystemStore.UsageIdentityFilename)));
			}
			finally
			{
				Directory.Delete(staging, true);
			}
		}

		[TestMethod]
		public async Task OpenReaderSurvivesEvictionOrPreventsUnlinkAsync()
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			using FilesystemBufferedPayload payload = await fixture.CreatePayloadAsync(new byte[29]);
			await using (BlobContents contents = await fixture.Store.MoveBufferedPayloadAndOpenAsync(s_namespace, s_blob, payload, CancellationToken.None))
			{
				if (OperatingSystem.IsWindows())
				{
					await Assert.ThrowsAsync<IOException>(() => fixture.Store.DeleteObjectAsync(s_namespace, s_blob));
					Assert.AreEqual(29L, fixture.Usage.EstimatedBytes);
				}
				else
				{
					await fixture.Store.DeleteObjectAsync(s_namespace, s_blob);
					Assert.AreEqual(0L, fixture.Usage.EstimatedBytes);
				}
				await using MemoryStream received = new MemoryStream();
				await contents.Stream.CopyToAsync(received);
				Assert.AreEqual(29L, received.Length);
			}
			await fixture.Store.DeleteObjectAsync(s_namespace, s_blob);
			Assert.AreEqual(0L, fixture.Usage.EstimatedBytes);
		}

		[TestMethod]
		public async Task BufferedMoveCancellationLeavesCallerOwnedStagingUnchangedAsync()
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			using FilesystemBufferedPayload payload = await fixture.CreatePayloadAsync(new byte[29]);
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			await cancellation.CancelAsync();
			await Assert.ThrowsExactlyAsync<OperationCanceledException>(() => fixture.Store.MoveBufferedPayloadAsync(s_namespace, s_blob, payload, cancellation.Token));
			Assert.AreEqual(0L, fixture.Usage.EstimatedBytes);
			Assert.IsTrue(File.Exists(payload.TempFile.FullName));
		}

		[TestMethod]
		public async Task CancellationRemovesOwnedUploadTemporaryFileAsync()
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			await using PausedStream source = new PausedStream(new byte[31]);
			Task upload = fixture.Store.PutObjectAsync(s_namespace, source, s_blob, cancellation.Token);
			try
			{
				await source.Copied.Task.WaitAsync(TimeSpan.FromSeconds(10));
				await cancellation.CancelAsync();
				await Assert.ThrowsAsync<OperationCanceledException>(() => upload.WaitAsync(s_testTimeout));
				Assert.AreEqual(0L, fixture.Usage.EstimatedBytes);
				Assert.AreEqual(0, Directory.EnumerateFiles(fixture.Root, "*", SearchOption.AllDirectories).Count(path => path != Path.Combine(fixture.Root, FileSystemStore.UsageIdentityFilename)));
			}
			finally
			{
				source.Resume.TrySetResult();
				await cancellation.CancelAsync();
			}
		}

		[TestMethod]
		public async Task FailedStreamRemovesTemporaryFileWithoutChangingUsageAsync()
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			await using FailingStream source = new FailingStream(new byte[31]);
			await Assert.ThrowsExactlyAsync<IOException>(() => fixture.Store.PutObjectAsync(s_namespace, source, s_blob));
			Assert.AreEqual(0L, fixture.Usage.EstimatedBytes);
			Assert.AreEqual(0, Directory.EnumerateFiles(fixture.Root, "*", SearchOption.AllDirectories).Count(path => path != Path.Combine(fixture.Root, FileSystemStore.UsageIdentityFilename)));
		}

		[TestMethod]
		[Timeout(60000)]
		public async Task NamespaceDeletionDuringUploadUsesFilesystemOutcomeAsync()
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			await using PausedStream source = new PausedStream(new byte[31]);
			Task upload = fixture.Store.PutObjectAsync(s_namespace, source, s_blob);
			try
			{
				await source.Copied.Task.WaitAsync(TimeSpan.FromSeconds(10));
				if (OperatingSystem.IsWindows())
				{
					// The active upload's FileShare.Read disallows recursive deletion on Windows.
					await Assert.ThrowsAsync<IOException>(() => fixture.Store.DeleteNamespaceAsync(s_namespace));
					Assert.IsFalse(fixture.Usage.HasCompleteBaseline);
				}
				else
				{
					await fixture.Store.DeleteNamespaceAsync(s_namespace);
				}
				source.Resume.SetResult();
				if (OperatingSystem.IsWindows())
				{
					// The failed deletion left the temporary file available for publication.
					await upload.WaitAsync(s_testTimeout);
				}
				else
				{
					// Deletion removed the temporary file; publication fails at the filesystem.
					await Assert.ThrowsAsync<IOException>(() => upload.WaitAsync(s_testTimeout));
				}
				await fixture.Store.DeleteNamespaceAsync(s_namespace);
				await fixture.Store.PutObjectAsync(s_namespace, new byte[13], s_blob);
				Assert.AreEqual(13L, fixture.Usage.EstimatedBytes);
				Assert.AreEqual(13L, await fixture.Store.CalculateDiskSpaceUsedAsync());
				Assert.IsTrue(fixture.Usage.HasCompleteBaseline);
			}
			finally
			{
				source.Resume.TrySetResult();
			}
		}

		[TestMethod]
		[Timeout(60000)]
		public async Task PartialNamespaceDeletionAllowsInflightPublicationAsync()
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			BlobId existing = new BlobId("abcd456789012345678901234567890123456789");
			await fixture.Store.PutObjectAsync(s_namespace, new byte[17], existing);
			await using PausedStream source = new PausedStream(new byte[31]);
			Task upload = fixture.Store.PutObjectAsync(s_namespace, source, s_blob);
			try
			{
				await source.Copied.Task.WaitAsync(TimeSpan.FromSeconds(10));
				Assert.ThrowsExactly<IOException>(() => fixture.Backend.DeleteNamespace(() =>
				{
					File.Delete(FileSystemStore.GetFilesystemPath(fixture.Root, s_namespace, existing).FullName);
					throw new IOException("Injected failure after partial recursive removal");
				}, CancellationToken.None));
				source.Resume.SetResult();
				await upload.WaitAsync(s_testTimeout);
				await using BlobContents contents = await fixture.Store.GetObjectAsync(s_namespace, s_blob, LastAccessTrackingFlags.DoTracking);
				Assert.AreEqual(31L, contents.Length);
				Assert.AreEqual(31L, await fixture.Store.CalculateDiskSpaceUsedAsync());
				Assert.IsFalse(fixture.Usage.HasCompleteBaseline, "Partial deletion leaves accounting uncertain even when the upload succeeds.");
			}
			finally
			{
				source.Resume.TrySetResult();
				await upload.WaitAsync(s_testTimeout);
			}
		}

		[TestMethod]
		public async Task PartialNamespaceDeletionRetainsEstimateAndInvalidatesCoverageAsync()
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			await fixture.Store.PutObjectAsync(s_namespace, new byte[17], s_blob);
			Assert.ThrowsExactly<IOException>(() => fixture.Backend.DeleteNamespace(() =>
			{
				File.Delete(FileSystemStore.GetFilesystemPath(fixture.Root, s_namespace, s_blob).FullName);
				throw new IOException("Injected failure after partial recursive removal");
			}, CancellationToken.None));
			Assert.AreEqual(17L, fixture.Usage.EstimatedBytes, "A failed recursive delete cannot supply an exact delta.");
			Assert.IsFalse(fixture.Usage.HasCompleteBaseline);
			await fixture.Store.DeleteNamespaceAsync(s_namespace);
			Assert.AreEqual(0L, fixture.Usage.EstimatedBytes);
			Assert.IsTrue(fixture.Usage.HasCompleteBaseline);
		}

		[TestMethod]
		[Timeout(60000)]
		public async Task DeleteBeforePublicationDoesNotSubtractUncommittedBytesAsync()
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			await using PausedStream source = new PausedStream(new byte[31]);
			Task upload = fixture.Store.PutObjectAsync(s_namespace, source, s_blob);
			try
			{
				await source.Copied.Task.WaitAsync(TimeSpan.FromSeconds(10));
				await fixture.Store.DeleteObjectAsync(s_namespace, s_blob);
				Assert.AreEqual(0L, fixture.Usage.EstimatedBytes);
				source.Resume.SetResult();
				await upload.WaitAsync(s_testTimeout);
				Assert.AreEqual(31L, fixture.Usage.EstimatedBytes);
				await fixture.Store.DeleteObjectAsync(s_namespace, s_blob);
				Assert.AreEqual(0L, fixture.Usage.EstimatedBytes);
			}
			finally
			{
				source.Resume.TrySetResult();
				await upload.WaitAsync(s_testTimeout);
			}
		}

		[TestMethod]
		public async Task ExistingNamespaceRetainsSignedDeltasWithoutClaimingCompleteBaselineAsync()
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			FileInfo file = FileSystemStore.GetFilesystemPath(fixture.Root, s_namespace, s_blob);
			file.Directory!.Create();
			await File.WriteAllBytesAsync(file.FullName, new byte[43]);
			Assert.IsFalse(fixture.Usage.HasCompleteBaseline);
			await fixture.Store.DeleteObjectAsync(s_namespace, s_blob);
			Assert.AreEqual(-43L, fixture.Usage.EstimatedBytes);
			await fixture.Store.DeleteObjectAsync(s_namespace, s_blob);
			Assert.AreEqual(-43L, fixture.Usage.EstimatedBytes);
			await fixture.Store.DeleteNamespaceAsync(s_namespace);
			Assert.IsTrue(fixture.Usage.HasCompleteBaseline);
			Assert.AreEqual(0L, fixture.Usage.EstimatedBytes);
		}

		[TestMethod]
		public async Task FailedBufferedStagingKeepsCommittedUsageAsync()
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			await fixture.Store.PutObjectAsync(s_namespace, new byte[17], s_blob);
			using FilesystemBufferedPayload payload = await fixture.CreatePayloadAsync(new byte[29]);
			File.Delete(payload.TempFile.FullName);
			await Assert.ThrowsExactlyAsync<FileNotFoundException>(() => fixture.Store.MoveBufferedPayloadAsync(s_namespace, s_blob, payload, CancellationToken.None));
			Assert.AreEqual(17L, fixture.Usage.EstimatedBytes);
			Assert.IsTrue(fixture.Usage.HasCompleteBaseline);
			Assert.AreEqual(17L, await fixture.Store.CalculateDiskSpaceUsedAsync());
		}

		[TestMethod]
		[DataRow(FilesystemUsageTrackingMode.Legacy, false)]
		[DataRow(FilesystemUsageTrackingMode.Legacy, true)]
		[DataRow(FilesystemUsageTrackingMode.Observe, false)]
		[DataRow(FilesystemUsageTrackingMode.Observe, true)]
		public async Task CleanupReclaimsAbandonedUploadsWithoutChangingCommittedUsageAsync(FilesystemUsageTrackingMode mode, bool perNamespace)
		{
			await using Fixture fixture = await Fixture.CreateAsync(mode);
			fixture.Settings.PerNamespaceGC = perNamespace;
			fixture.Settings.MaxSizeBytes = 80;
			await fixture.Store.PutObjectAsync(s_namespace, new byte[17], s_blob);
			FileInfo committed = FileSystemStore.GetFilesystemPath(fixture.Root, s_namespace, s_blob);
			File.SetLastWriteTimeUtc(committed.FullName, DateTime.UtcNow);
			string temporary = committed.FullName + ".abandoned.1";
			await File.WriteAllBytesAsync(temporary, new byte[100]);
			File.SetLastWriteTimeUtc(temporary, DateTime.UnixEpoch);
			long trackedBytes = mode == FilesystemUsageTrackingMode.Observe ? 17 : 0;
			Assert.AreEqual(trackedBytes, fixture.Usage.EstimatedBytes);
			Assert.AreEqual(117L, await fixture.Store.CalculateDiskSpaceUsedAsync());
			Assert.AreEqual(1UL, await fixture.Store.CleanupAsync());
			Assert.AreEqual(trackedBytes, fixture.Usage.EstimatedBytes);
			Assert.AreEqual(17L, await fixture.Store.CalculateDiskSpaceUsedAsync());
			Assert.IsFalse(File.Exists(temporary));
			Assert.IsTrue(File.Exists(committed.FullName));
		}

		[TestMethod]
		[DataRow(FilesystemUsageTrackingMode.Legacy, false)]
		[DataRow(FilesystemUsageTrackingMode.Legacy, true)]
		[DataRow(FilesystemUsageTrackingMode.Observe, false)]
		[DataRow(FilesystemUsageTrackingMode.Observe, true)]
		[Timeout(60000)]
		public async Task CleanupPreservesActiveUploadsAndStopsWithoutProgressAsync(FilesystemUsageTrackingMode mode, bool perNamespace)
		{
			Mock<ILogger<FileSystemStore>> logger = new Mock<ILogger<FileSystemStore>>();
			await using Fixture fixture = await Fixture.CreateAsync(mode, logger.Object);
			fixture.Settings.PerNamespaceGC = perNamespace;
			fixture.Settings.MaxSizeBytes = 20;
			await using PausedStream source = new PausedStream(new byte[31]);
			Task upload = fixture.Store.PutObjectAsync(s_namespace, source, s_blob);
			try
			{
				await source.Copied.Task.WaitAsync(s_testTimeout);
				string temporary = Directory.EnumerateFiles(fixture.Root, "*", SearchOption.AllDirectories).Single(path => path != Path.Combine(fixture.Root, FileSystemStore.UsageIdentityFilename));
				File.SetLastWriteTimeUtc(temporary, DateTime.UnixEpoch);
				Assert.AreEqual(31L, await fixture.Store.CalculateDiskSpaceUsedAsync());
				Assert.AreEqual(0UL, await fixture.Store.CleanupAsync().WaitAsync(s_testTimeout));
				Assert.IsTrue(File.Exists(temporary));
				Assert.AreEqual(0L, fixture.Usage.EstimatedBytes);
				Assert.AreEqual(1, logger.Invocations.Count(invocation => invocation.Method.Name == "Log" && invocation.Arguments[2].ToString()!.StartsWith("Filesystem cleanup running.", StringComparison.Ordinal)));
				source.Resume.SetResult();
				await upload.WaitAsync(s_testTimeout);
				Assert.AreEqual(1UL, await fixture.Store.CleanupAsync().WaitAsync(s_testTimeout));
				Assert.AreEqual(0L, await fixture.Store.CalculateDiskSpaceUsedAsync());
				Assert.AreEqual(0L, fixture.Usage.EstimatedBytes);
			}
			finally
			{
				source.Resume.TrySetResult();
				await upload.WaitAsync(s_testTimeout);
			}
		}

		[TestMethod]
		public async Task MultiNamespaceDeletesUpdateEachNamespaceAsync()
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			NamespaceId second = new NamespaceId("second");
			await fixture.Store.PutObjectAsync(s_namespace, new byte[17], s_blob);
			await fixture.Store.PutObjectAsync(second, new byte[29], s_blob);
			await fixture.Store.DeleteObjectAsync(new[] { s_namespace, second }, s_blob);
			Assert.AreEqual(0L, fixture.Usage.EstimatedBytes);
			Assert.AreEqual(0L, fixture.Tracker.GetUsage(second).EstimatedBytes);
		}

		[TestMethod]
		public async Task PublishesNamespaceEstimatedUsageAndCoverageAsOtelGaugesAsync()
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			Dictionary<string, double> measurements = new Dictionary<string, double>();
			using MeterListener listener = new MeterListener();
			listener.InstrumentPublished = (instrument, current) =>
			{
				if (instrument.Meter == fixture.Meter)
				{
					current.EnableMeasurementEvents(instrument);
				}
			};
			listener.SetMeasurementEventCallback<long>((instrument, value, tags, _) =>
			{
				Assert.AreEqual("By", instrument.Unit);
				Assert.AreEqual(1, tags.Length);
				Assert.AreEqual("namespace", tags[0].Key);
				Assert.AreEqual(s_namespace.ToString(), tags[0].Value);
				measurements[instrument.Name] = value;
			});
			listener.SetMeasurementEventCallback<double>((instrument, value, _, _) => measurements[instrument.Name] = value);
			listener.Start();
			using FilesystemBufferedPayload payload = await fixture.CreatePayloadAsync(new byte[101]);
			await fixture.Store.PutObjectAsync(s_namespace, new byte[37], s_blob);
			listener.RecordObservableInstruments();
			Assert.AreEqual(37d, measurements["filesystem.usage.estimated_bytes"]);
			Assert.AreEqual(1d, measurements["filesystem.usage.coverage"]);
			await fixture.Store.DeleteObjectAsync(s_namespace, s_blob);
			listener.RecordObservableInstruments();
			Assert.AreEqual(0d, measurements["filesystem.usage.estimated_bytes"]);
		}

		[TestMethod]
		public async Task PartialOtelEstimateDoesNotReportNegativeUsageOrCompleteCoverageAsync()
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			FileInfo file = FileSystemStore.GetFilesystemPath(fixture.Root, s_namespace, s_blob);
			file.Directory!.Create();
			await File.WriteAllBytesAsync(file.FullName, new byte[43]);
			long? bytes = null;
			double? coverage = null;
			using MeterListener listener = new MeterListener();
			listener.InstrumentPublished = (instrument, current) =>
			{
				if (instrument.Meter == fixture.Meter)
				{
					current.EnableMeasurementEvents(instrument);
				}
			};
			listener.SetMeasurementEventCallback<long>((instrument, value, _, _) =>
			{
				if (instrument.Name == "filesystem.usage.estimated_bytes")
				{
					bytes = value;
				}
			});
			listener.SetMeasurementEventCallback<double>((instrument, value, _, _) =>
			{
				if (instrument.Name == "filesystem.usage.coverage")
				{
					coverage = value;
				}
			});
			listener.Start();
			await fixture.Store.DeleteObjectAsync(s_namespace, s_blob);
			listener.RecordObservableInstruments();
			Assert.AreEqual(-43L, fixture.Usage.EstimatedBytes);
			Assert.AreEqual(0L, bytes);
			Assert.AreEqual(0d, coverage);
		}

		[TestMethod]
		public async Task LegacyModeDoesNotClaimUsageAndModeIsRestartScopedAsync()
		{
			await using Fixture fixture = await Fixture.CreateAsync(FilesystemUsageTrackingMode.Legacy);
			fixture.Settings.UsageTracking.Mode = FilesystemUsageTrackingMode.Observe;
			await fixture.Store.PutObjectAsync(s_namespace, new byte[17], s_blob);
			Assert.AreEqual(0L, fixture.Usage.EstimatedBytes);
			Assert.IsFalse(fixture.Usage.HasCompleteBaseline);
			Assert.AreEqual(17L, await fixture.Store.CalculateDiskSpaceUsedAsync());
		}

		private static ValueTask ContinueScanAsync(CancellationToken token)
		{
			token.ThrowIfCancellationRequested();
			return ValueTask.CompletedTask;
		}

		[TestMethod]
		[Timeout(60000)]
		[DoNotParallelize]
		public async Task PopulatedCacheReachesCompleteCoverageAndRepairsExternalChangesAsync()
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			FileInfo file = FileSystemStore.GetFilesystemPath(fixture.Root, s_namespace, s_blob);
			file.Directory!.Create();
			await File.WriteAllBytesAsync(file.FullName, new byte[17]);
			await File.WriteAllBytesAsync(file.FullName + ".abandoned-upload", new byte[100]);
			Assert.AreEqual(0L, fixture.Usage.EstimatedBytes);
			int missingDirectoryExceptions = 0;
			EventHandler<FirstChanceExceptionEventArgs> onException = (_, args) =>
			{
				if (args.Exception is DirectoryNotFoundException)
				{
					Interlocked.Increment(ref missingDirectoryExceptions);
				}
			};
			AppDomain.CurrentDomain.FirstChanceException += onException;
			try
			{
				for (int leaf = 0; leaf < FilesystemUsageTracker.LeafCount; leaf++)
				{
					await fixture.Backend.ReconcileLeafAsync(leaf, ContinueScanAsync, CancellationToken.None);
				}
			}
			finally
			{
				AppDomain.CurrentDomain.FirstChanceException -= onException;
			}
			Assert.AreEqual(0, missingDirectoryExceptions);
			Assert.AreEqual(17L, fixture.Usage.EstimatedBytes);
			Assert.IsTrue(fixture.Usage.HasCompleteBaseline);
			await File.WriteAllBytesAsync(file.FullName, new byte[29]);
			await fixture.Backend.ReconcileLeafAsync(0x0123, ContinueScanAsync, CancellationToken.None);
			Assert.AreEqual(29L, fixture.Usage.EstimatedBytes);
			File.Delete(file.FullName);
			await fixture.Backend.ReconcileLeafAsync(0x0123, ContinueScanAsync, CancellationToken.None);
			Assert.AreEqual(0L, fixture.Usage.EstimatedBytes);
			Assert.IsTrue(fixture.Usage.HasCompleteBaseline);
		}

		[TestMethod]
		[Timeout(60000)]
		public async Task ReconciliationCompletesDuringWritesAndReportsGrossChurnAsync()
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			await fixture.Store.PutObjectAsync(s_namespace, new byte[17], s_blob);
			BlobId added = new BlobId("0123000000000000000000000000000000000000");
			TaskCompletionSource paused = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource resume = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int calls = 0;
			Task scan = fixture.Backend.ReconcileLeafAsync(0x0123, async token =>
			{
				if (Interlocked.Increment(ref calls) == 1)
				{
					paused.TrySetResult();
					await resume.Task.WaitAsync(token);
				}
			}, CancellationToken.None);
			try
			{
				await paused.Task.WaitAsync(s_testTimeout);
				await fixture.Store.PutObjectAsync(s_namespace, new byte[17], added);
				await fixture.Store.DeleteObjectAsync(s_namespace, s_blob);
			}
			finally
			{
				resume.TrySetResult();
				await scan.WaitAsync(s_testTimeout);
			}
			// Net change is zero, but both operations can overlap enumeration.
			Assert.AreEqual(34L, fixture.Backend.Usage.ScanChurnBytes);
			long? exportedChurn = null;
			using MeterListener listener = new MeterListener();
			listener.InstrumentPublished = (instrument, current) =>
			{
				if (instrument.Meter == fixture.Meter && instrument.Name == "filesystem.usage.scan_churn_bytes")
				{
					current.EnableMeasurementEvents(instrument);
				}
			};
			listener.SetMeasurementEventCallback<long>((_, value, _, _) => exportedChurn = value);
			listener.Start();
			listener.RecordObservableInstruments();
			Assert.AreEqual(34L, exportedChurn);
			Assert.IsTrue(fixture.Usage.HasCompleteBaseline);
			Assert.IsTrue(Math.Abs(fixture.Usage.EstimatedBytes - 17L) <= fixture.Backend.Usage.ScanChurnBytes);
			await fixture.Backend.ReconcileLeafAsync(0x0123, ContinueScanAsync, CancellationToken.None);
			Assert.AreEqual(17L, fixture.Usage.EstimatedBytes);
			Assert.AreEqual(0L, fixture.Backend.Usage.ScanChurnBytes);
		}

		[TestMethod]
		public async Task ReconciliationContinuesWhenQueuedFilesAreDeletedAsync()
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			BlobId[] blobs =
			{
				s_blob,
				new BlobId("0123000000000000000000000000000000000000"),
				new BlobId("0123000000000000000000000000000000000001")
			};
			foreach (BlobId blob in blobs)
			{
				await fixture.Store.PutObjectAsync(s_namespace, new byte[17], blob);
			}
			int visited = 0;
			await fixture.Backend.ReconcileLeafAsync(0x0123, async token =>
			{
				if (++visited == 1)
				{
					// The iterator already holds directory entries for the remaining files.
					foreach (BlobId blob in blobs)
					{
						await fixture.Store.DeleteObjectAsync(s_namespace, blob, token);
					}
				}
			}, CancellationToken.None);
			Assert.IsTrue(fixture.Usage.HasCompleteBaseline);
			// Platforms may cache file lengths during enumeration; either result is valid scan drift.
			Assert.IsTrue(fixture.Usage.EstimatedBytes >= 17L);
			Assert.IsTrue(fixture.Usage.EstimatedBytes <= fixture.Backend.Usage.ScanChurnBytes);
			await fixture.Backend.ReconcileLeafAsync(0x0123, ContinueScanAsync, CancellationToken.None);
			Assert.AreEqual(0L, fixture.Usage.EstimatedBytes);
			Assert.IsTrue(fixture.Usage.HasCompleteBaseline);
		}

		[TestMethod]
		public async Task CancellationPreservesThePreviousEstimateAndCursorAsync()
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			await fixture.Store.PutObjectAsync(s_namespace, new byte[17], s_blob);
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			try
			{
				await fixture.Backend.ReconcileLeafAsync(0x0123, async token =>
				{
					await cancellation.CancelAsync();
					token.ThrowIfCancellationRequested();
				}, cancellation.Token);
				Assert.Fail("The scan must honor cancellation.");
			}
			catch (OperationCanceledException)
			{
			}
			Assert.AreEqual(17L, fixture.Usage.EstimatedBytes);
			Assert.AreEqual(0, fixture.Backend.Usage.NextLeaf);
			Assert.IsTrue(fixture.Usage.HasCompleteBaseline);
			await fixture.Backend.ReconcileLeafAsync(0x0123, ContinueScanAsync, CancellationToken.None);
			Assert.IsTrue(fixture.Usage.HasCompleteBaseline);
		}

		[TestMethod]
		public async Task CheckpointRestoresBaselineAndCursorBeforeNewMutationsAsync()
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			await fixture.Store.PutObjectAsync(s_namespace, new byte[17], s_blob);
			await fixture.Backend.ReconcileLeafAsync(0x0123, ContinueScanAsync, CancellationToken.None);
			fixture.Backend.Usage.AdvanceCursor(0x0123);
			await fixture.Store.SaveUsageCheckpointsAsync(CancellationToken.None);
			BlobId external = new BlobId("4567000000000000000000000000000000000000");
			FileInfo file = FileSystemStore.GetFilesystemPath(fixture.Root, s_namespace, external);
			file.Directory!.Create();
			await File.WriteAllBytesAsync(file.FullName, new byte[11]);
			await using Fixture restarted = await Fixture.CreateAsync(root: fixture.Root, cleanup: false);
			Assert.AreEqual(17L, restarted.Usage.EstimatedBytes, "Startup must restore metadata without inventorying blobs.");
			Assert.IsTrue(restarted.Usage.HasCompleteBaseline);
			Assert.AreEqual(0x0124, restarted.Backend.Usage.NextLeaf);
			await restarted.Store.PutObjectAsync(s_namespace, new byte[19], new BlobId("0123000000000000000000000000000000000000"));
			Assert.AreEqual(36L, restarted.Usage.EstimatedBytes);
			await restarted.Backend.ReconcileLeafAsync(0x4567, ContinueScanAsync, CancellationToken.None);
			Assert.AreEqual(47L, restarted.Usage.EstimatedBytes);
			await restarted.Store.SaveUsageCheckpointsAsync(CancellationToken.None);
			Assert.AreEqual(47L, await restarted.Store.CalculateDiskSpaceUsedAsync());
			Assert.IsFalse(restarted.Store.GetObjectsOlderThen(DateTime.MaxValue).Any(f => f.Name == FileSystemStore.UsageIdentityFilename));
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task CheckpointsSurvivePreservingOnlyTheCacheRootAsync(bool trailingRootSeparator)
		{
			await using Fixture fixture = await Fixture.CreateAsync(trailingRootSeparator: trailingRootSeparator);
			await fixture.Store.PutObjectAsync(s_namespace, new byte[17], s_blob);
			await fixture.Store.SaveUsageCheckpointsAsync(CancellationToken.None);
			await File.WriteAllBytesAsync(Path.Combine(fixture.Store.UsageCheckpointDirectory, "unfinished.tmp"), new byte[100]);
			Assert.AreEqual(17L, await fixture.Store.CalculateDiskSpaceUsedAsync());
			Assert.AreEqual(1, fixture.Store.GetObjectsOlderThen(DateTime.MaxValue).Count());
			Assert.AreEqual(1, fixture.Store.GetLeastRecentlyAccessedObjects().Count());
			CollectionAssert.AreEqual(new[] { s_namespace }, await fixture.Store.ListNamespaces().ToArrayAsync());
			string remountedRoot = Path.Combine(Path.GetDirectoryName(fixture.Root)!, "remounted");
			Directory.Move(fixture.Root, remountedRoot);
			await using Fixture restarted = await Fixture.CreateAsync(root: remountedRoot, cleanup: false);
			Assert.AreEqual(17L, restarted.Usage.EstimatedBytes);
			Assert.IsTrue(restarted.Usage.HasCompleteBaseline);
		}

		[TestMethod]
		[Timeout(60000)]
		public async Task DeletedNamespacesStopScanningAndCheckpointingUntilRecreatedAsync()
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			await fixture.Store.PutObjectAsync(s_namespace, new byte[17], s_blob);
			await fixture.Store.SaveUsageCheckpointsAsync(CancellationToken.None);
			Directory.Delete(Path.Combine(fixture.Root, s_namespace.ToString()), true);
			await using Fixture restarted = await Fixture.CreateAsync(root: fixture.Root, cleanup: false);
			Assert.AreEqual(17L, restarted.Usage.EstimatedBytes);
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			Task worker = Task.Run(() => restarted.Store.RunMaintenanceAsync(cancellation.Token));
			try
			{
				Stopwatch deadline = Stopwatch.StartNew();
				while ((restarted.Usage.EstimatedBytes != 0 || Directory.GetFiles(restarted.Store.UsageCheckpointDirectory, "*.bin").Length != 0) && deadline.Elapsed < s_testTimeout)
				{
					await Task.Delay(10);
				}
				Assert.AreEqual(0L, restarted.Usage.EstimatedBytes);
				Assert.AreEqual(0, restarted.Backend.Usage.NextLeaf);
			}
			finally
			{
				await cancellation.CancelAsync();
				await worker.WaitAsync(s_testTimeout);
			}
			await restarted.Store.SaveUsageCheckpointsAsync(CancellationToken.None);
			Assert.AreEqual(0, Directory.GetFiles(restarted.Store.UsageCheckpointDirectory, "*.bin").Length);
			await restarted.Store.PutObjectAsync(s_namespace, new byte[11], s_blob);
			await restarted.Store.SaveUsageCheckpointsAsync(CancellationToken.None);
			await using Fixture restored = await Fixture.CreateAsync(root: fixture.Root, cleanup: false);
			Assert.AreEqual(11L, restored.Usage.EstimatedBytes);
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task InvalidCheckpointFallsBackToMeasurementAsync(bool replaceIdentity)
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			await fixture.Store.PutObjectAsync(s_namespace, new byte[17], s_blob);
			await fixture.Store.SaveUsageCheckpointsAsync(CancellationToken.None);
			if (replaceIdentity)
			{
				File.Delete(Path.Combine(fixture.Root, FileSystemStore.UsageIdentityFilename));
			}
			else
			{
				string checkpoint = Directory.GetFiles(fixture.Store.UsageCheckpointDirectory, "*.bin").Single();
				await File.WriteAllBytesAsync(checkpoint, new byte[100]);
			}
			await using Fixture restarted = await Fixture.CreateAsync(root: fixture.Root, cleanup: false);
			Assert.AreEqual(0L, restarted.Usage.EstimatedBytes);
			Assert.IsFalse(restarted.Usage.HasCompleteBaseline);
			await restarted.Backend.ReconcileLeafAsync(0x0123, ContinueScanAsync, CancellationToken.None);
			Assert.AreEqual(17L, restarted.Usage.EstimatedBytes);
		}

		[TestMethod]
		public async Task CorruptIdentityIsReplacedAndCheckpointsRecoverAsync()
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			await fixture.Store.PutObjectAsync(s_namespace, new byte[17], s_blob);
			await fixture.Store.SaveUsageCheckpointsAsync(CancellationToken.None);
			await File.WriteAllBytesAsync(Path.Combine(fixture.Root, FileSystemStore.UsageIdentityFilename), new byte[3]);
			await using Fixture restarted = await Fixture.CreateAsync(root: fixture.Root, cleanup: false);
			Assert.AreEqual(0L, restarted.Usage.EstimatedBytes);
			Assert.IsFalse(restarted.Usage.HasCompleteBaseline);
			await restarted.Backend.ReconcileLeafAsync(0x0123, ContinueScanAsync, CancellationToken.None);
			await restarted.Store.SaveUsageCheckpointsAsync(CancellationToken.None);
			await using Fixture restored = await Fixture.CreateAsync(root: fixture.Root, cleanup: false);
			Assert.AreEqual(17L, restored.Usage.EstimatedBytes);
		}

		[TestMethod]
		public async Task CancelledCheckpointPreservesPreviousSavedBaselineAsync()
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			await fixture.Store.PutObjectAsync(s_namespace, new byte[17], s_blob);
			await fixture.Store.SaveUsageCheckpointsAsync(CancellationToken.None);
			await fixture.Store.PutObjectAsync(s_namespace, new byte[11], new BlobId("0123000000000000000000000000000000000000"));
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			await cancellation.CancelAsync();
			await Assert.ThrowsAsync<OperationCanceledException>(() => fixture.Store.SaveUsageCheckpointsAsync(cancellation.Token));
			await using Fixture restarted = await Fixture.CreateAsync(root: fixture.Root, cleanup: false);
			Assert.AreEqual(17L, restarted.Usage.EstimatedBytes);
			await restarted.Backend.ReconcileLeafAsync(0x0123, ContinueScanAsync, CancellationToken.None);
			Assert.AreEqual(28L, restarted.Usage.EstimatedBytes);
		}

		[TestMethod]
		public async Task FailedCheckpointWritePreservesAgeAndCanRetryAsync()
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			await fixture.Store.PutObjectAsync(s_namespace, new byte[17], s_blob);
			Directory.Delete(fixture.Store.UsageCheckpointDirectory);
			await File.WriteAllTextAsync(fixture.Store.UsageCheckpointDirectory, "blocks directory creation");
			await fixture.Store.SaveUsageCheckpointsAsync(CancellationToken.None);
			Assert.AreEqual(0L, fixture.Backend.Usage.LastCheckpointTicks);
			File.Delete(fixture.Store.UsageCheckpointDirectory);
			await fixture.Store.SaveUsageCheckpointsAsync(CancellationToken.None);
			Assert.IsTrue(fixture.Backend.Usage.LastCheckpointTicks > 0);
			await using Fixture restored = await Fixture.CreateAsync(root: fixture.Root, cleanup: false);
			Assert.AreEqual(17L, restored.Usage.EstimatedBytes);
		}

		[TestMethod]
		[Timeout(60000)]
		[DataRow(FilesystemUsageTrackingMode.Observe)]
		[DataRow(FilesystemUsageTrackingMode.Tracked)]
		public async Task BackgroundWorkerDiscoversUntouchedNamespacesAndSavesProgressAsync(FilesystemUsageTrackingMode mode)
		{
			await using Fixture fixture = await Fixture.CreateAsync(mode);
			Directory.CreateDirectory(Path.Combine(fixture.Root, "lost+found"));
			BlobId first = new BlobId("0000000000000000000000000000000000000001");
			FileInfo file = FileSystemStore.GetFilesystemPath(fixture.Root, s_namespace, first);
			file.Directory!.Create();
			await File.WriteAllBytesAsync(file.FullName, new byte[23]);
			CollectionAssert.AreEqual(new[] { s_namespace }, await fixture.Store.ListNamespaces().ToArrayAsync());
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			Task worker = Task.Run(() => fixture.Store.RunMaintenanceAsync(cancellation.Token));
			try
			{
				Stopwatch deadline = Stopwatch.StartNew();
				while (fixture.Usage.EstimatedBytes != 23 && deadline.Elapsed < s_testTimeout)
				{
					await Task.Delay(10);
				}
				Assert.AreEqual(23L, fixture.Usage.EstimatedBytes);
			}
			finally
			{
				await cancellation.CancelAsync();
				await worker.WaitAsync(s_testTimeout);
			}
			Assert.IsTrue(fixture.Backend.Usage.NextLeaf > 0);
			await using Fixture restarted = await Fixture.CreateAsync(mode, root: fixture.Root, cleanup: false);
			Assert.AreEqual(23L, restarted.Usage.EstimatedBytes);
			Assert.AreEqual(fixture.Backend.Usage.NextLeaf, restarted.Backend.Usage.NextLeaf);
		}

		[TestMethod]
		public void UncertainMutationDuringScanKeepsCoverageUncertain()
		{
			using Meter meter = new Meter("FilesystemUncertainScanTest");
			FilesystemUsageTracker tracker = CreateTracker(FilesystemUsageTrackingMode.Observe, meter);
			FilesystemUsageTracker.NamespaceAccountingState usage = tracker.RegisterNamespace(s_namespace, knownEmpty: true);
			usage.Record(0x0123, 17);
			usage.BeginScan(0x0123);
			usage.MarkUncertain(0x0123);
			usage.CompleteScan(0x0123, 13);
			Assert.AreEqual(13L, usage.EstimatedBytes);
			Assert.IsFalse(tracker.GetUsage(s_namespace).HasCompleteBaseline);
			usage.BeginScan(0x0123);
			usage.Record(0x0123, 11);
			usage.CompleteScan(0x0123, 24);
			Assert.IsTrue(tracker.GetUsage(s_namespace).HasCompleteBaseline);
			Assert.AreEqual(11L, usage.ScanChurnBytes);
		}

		[TestMethod]
		public void SnapshotDoesNotClearMutationsRecordedAfterCapture()
		{
			using Meter meter = new Meter("FilesystemSnapshotTest");
			FilesystemUsageTracker tracker = CreateTracker(FilesystemUsageTrackingMode.Observe, meter);
			FilesystemUsageTracker.NamespaceAccountingState usage = tracker.RegisterNamespace(s_namespace, knownEmpty: false);
			usage.Record(0x0123, -17);
			usage.BeginScan(0x0123);
			usage.Record(0x0123, 29);
			usage.CompleteScan(0x0123, 41);
			using FilesystemUsageSnapshot snapshot = usage.CreateSnapshot();
			usage.Record(0x0123, 11);
			usage.CheckpointSaved(DateTime.UtcNow.Ticks);
			Assert.AreEqual(52L, usage.EstimatedBytes);
			Assert.AreEqual(29L, usage.ScanChurnBytes);
			tracker.RestoreNamespace(s_namespace, snapshot, DateTime.UtcNow.Ticks);
			Assert.AreEqual(52L, tracker.GetUsage(s_namespace).EstimatedBytes);
		}

		[TestMethod]
		public async Task ConstructorDoesNotAccessCheckpointStorageAsync()
		{
			await using Fixture fixture = new Fixture();
			Assert.IsFalse(Directory.Exists(fixture.Root));
			Assert.IsFalse(Directory.Exists(fixture.Store.UsageCheckpointDirectory));
			await fixture.Store.InitializeUsageTrackingAsync(CancellationToken.None);
			Assert.IsTrue(Directory.Exists(fixture.Store.UsageCheckpointDirectory));
		}

		[TestMethod]
		public async Task RestorePreservesWritesReportedBeforeInitializationAsync()
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			await fixture.Store.PutObjectAsync(s_namespace, new byte[17], s_blob);
			await fixture.Store.SaveUsageCheckpointsAsync(CancellationToken.None);
			await using Fixture restarted = new Fixture(root: fixture.Root, cleanup: false);
			await restarted.Store.PutObjectAsync(s_namespace, new byte[11], new BlobId("0123000000000000000000000000000000000000"));
			Assert.AreEqual(11L, restarted.Usage.EstimatedBytes);
			await restarted.Store.InitializeUsageTrackingAsync(CancellationToken.None);
			Assert.AreEqual(28L, restarted.Usage.EstimatedBytes);
			await restarted.Store.InitializeUsageTrackingAsync(CancellationToken.None);
			Assert.AreEqual(28L, restarted.Usage.EstimatedBytes);
		}

		[TestMethod]
		public async Task MissingDiscoveryEntryDoesNotClearExistingNamespaceAsync()
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			await fixture.Store.PutObjectAsync(s_namespace, new byte[17], s_blob);
			await fixture.Store.SaveUsageCheckpointsAsync(CancellationToken.None);
			HashSet<NamespaceId> incomplete = new HashSet<NamespaceId>();
			fixture.Store.ReconcileDiscoveredNamespaces(incomplete);
			Assert.IsTrue(incomplete.Contains(s_namespace));
			Assert.AreEqual(17L, fixture.Usage.EstimatedBytes);
			Assert.AreEqual(1, Directory.GetFiles(fixture.Store.UsageCheckpointDirectory, "*.bin").Length);
		}

		[TestMethod]
		public async Task RecursiveCacheEnumerationToleratesNamespaceDisappearanceAsync()
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			NamespaceId removed = new NamespaceId("removed");
			await fixture.Store.PutObjectAsync(s_namespace, new byte[17], s_blob);
			await fixture.Store.PutObjectAsync(removed, new byte[11], s_blob);
			using IEnumerator<FileInfo> files = fixture.Store.GetObjectsOlderThen(DateTime.MaxValue).GetEnumerator();
			Assert.IsTrue(files.MoveNext());
			NamespaceId other = files.Current.FullName.Contains(Path.DirectorySeparatorChar + s_namespace.ToString() + Path.DirectorySeparatorChar, StringComparison.Ordinal) ? removed : s_namespace;
			Directory.Delete(Path.Combine(fixture.Root, other.ToString()), true);
			while (files.MoveNext())
			{
				Assert.IsTrue(FileSystemStore.IsCommittedBlob(files.Current));
			}
		}

		[TestMethod]
		public async Task ReconciliationUsesBlobHashDirectoryCasingAsync()
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			BlobId blob = new BlobId("abcd000000000000000000000000000000000000");
			FileInfo file = FileSystemStore.GetFilesystemPath(fixture.Root, s_namespace, blob);
			file.Directory!.Create();
			await File.WriteAllBytesAsync(file.FullName, new byte[17]);
			await fixture.Backend.ReconcileLeafAsync(0xabcd, ContinueScanAsync, CancellationToken.None);
			Assert.AreEqual(17L, fixture.Usage.EstimatedBytes);
		}

		[TestMethod]
		[DataRow(long.MinValue)]
		[DataRow(long.MaxValue)]
		[DataRow(-17L)]
		[DataRow(0L)]
		public async Task CompactCheckpointRoundTripsSignedBytesAsync(long bytes)
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			using FilesystemUsageSnapshot snapshot = new FilesystemUsageSnapshot();
			snapshot.RentPage(0xab)[0xcd] = new FilesystemLeafUsage { Bytes = bytes, ScanChurn = 9 };
			Array.Fill(snapshot.MeasuredLeaves, -1L);
			Guid identity = Guid.NewGuid();
			string path = Path.Combine(fixture.Store.UsageCheckpointDirectory, FilesystemUsageCheckpoint.Filename(s_namespace));
			await FilesystemUsageCheckpoint.WriteAsync(path, identity, s_namespace, snapshot, DateTime.UtcNow.Ticks, CancellationToken.None);
			Assert.IsTrue(new FileInfo(path).Length < 512);
			byte[] checkpoint = await File.ReadAllBytesAsync(path);
			Assert.AreEqual(1, BinaryPrimitives.ReadInt32LittleEndian(checkpoint));
			(NamespaceId ns, FilesystemUsageSnapshot restored, long _) = await FilesystemUsageCheckpoint.ReadAsync(path, identity, CancellationToken.None);
			using (restored)
			{
				Assert.AreEqual(s_namespace, ns);
				Assert.AreEqual((bytes, 9L), restored.CalculateTotals());
				CollectionAssert.AreEqual(snapshot.MeasuredLeaves, restored.MeasuredLeaves);
			}
		}

		[TestMethod]
		[DoNotParallelize]
		public async Task DenseCheckpointAvoidsDenseEncodingAndLargeSnapshotAllocationsAsync()
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			FilesystemUsageTracker.NamespaceAccountingState usage = fixture.Backend.Usage;
			for (int leaf = 0; leaf < FilesystemUsageTracker.LeafCount; leaf++)
			{
				usage.Record(leaf, 64 * 1024 * 1024);
			}
			using (FilesystemUsageSnapshot warmup = usage.CreateSnapshot())
			{
				Assert.AreEqual(usage.EstimatedBytes, warmup.CalculateTotals().Bytes);
			}
			long before = GC.GetAllocatedBytesForCurrentThread();
			using FilesystemUsageSnapshot snapshot = usage.CreateSnapshot();
			long allocated = GC.GetAllocatedBytesForCurrentThread() - before;
			Assert.IsTrue(allocated < 32 * 1024, $"Warm snapshot allocated {allocated} bytes");
			Guid identity = Guid.NewGuid();
			string path = Path.Combine(fixture.Store.UsageCheckpointDirectory, FilesystemUsageCheckpoint.Filename(s_namespace));
			await FilesystemUsageCheckpoint.WriteAsync(path, identity, s_namespace, snapshot, DateTime.UtcNow.Ticks, CancellationToken.None);
			long checkpointBytes = new FileInfo(path).Length;
			Assert.IsTrue(checkpointBytes < 400 * 1024, $"Dense checkpoint uses {checkpointBytes} bytes");
			Console.WriteLine($"Dense checkpoint: {checkpointBytes} bytes; warm snapshot allocation: {allocated} bytes.");
		}

		[TestMethod]
		public void RestoredAccountingDoesNotAliasSnapshotBuffers()
		{
			using Meter meter = new Meter("FilesystemSnapshotOwnershipTest");
			FilesystemUsageTracker tracker = CreateTracker(FilesystemUsageTrackingMode.Observe, meter);
			using FilesystemUsageSnapshot snapshot = new FilesystemUsageSnapshot();
			snapshot.RentPage(0)[0].Bytes = 17;
			snapshot.MeasuredLeaves[0] = 1;
			tracker.RestoreNamespace(s_namespace, snapshot, DateTime.UtcNow.Ticks);
			snapshot.Pages[0]![0].Bytes = 999;
			snapshot.MeasuredLeaves[0] = 0;
			FilesystemUsageTracker.NamespaceAccountingState usage = tracker.RegisterNamespace(s_namespace, knownEmpty: false);
			Assert.AreEqual(17L, usage.EstimatedBytes);
			Assert.AreEqual(1.0 / FilesystemUsageTracker.LeafCount, usage.Coverage);
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task UsageStorageReclaimsOnlyStaleMetadataTemporaryFilesAsync(bool restart)
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			await fixture.Store.PutObjectAsync(s_namespace, new byte[17], s_blob);
			await fixture.Store.SaveUsageCheckpointsAsync(CancellationToken.None);
			string checkpoint = Directory.GetFiles(fixture.Store.UsageCheckpointDirectory, "*.bin").Single();
			string retained = Path.Combine(fixture.Store.UsageCheckpointDirectory, "retained.bin");
			byte[] saved = new byte[100];
			await File.WriteAllBytesAsync(retained, saved);
			DateTime stale = DateTime.UtcNow.AddHours(-2);
			File.SetLastWriteTimeUtc(checkpoint, stale);
			File.SetLastWriteTimeUtc(retained, stale);
			string[] abandoned =
			{
				checkpoint + "." + Guid.NewGuid().ToString("N") + ".tmp",
				Path.Combine(fixture.Store.UsageCheckpointDirectory, Guid.NewGuid().ToString("N") + ".identity.tmp")
			};
			foreach (string path in abandoned)
			{
				await File.WriteAllBytesAsync(path, new byte[100]);
				File.SetLastWriteTimeUtc(path, stale);
			}
			string fresh = Path.Combine(fixture.Store.UsageCheckpointDirectory, "fresh.tmp");
			await File.WriteAllBytesAsync(fresh, new byte[100]);
			string outside = Path.Combine(fixture.Root, "outside.tmp");
			await File.WriteAllBytesAsync(outside, new byte[100]);
			File.SetLastWriteTimeUtc(outside, stale);
			string active = Path.Combine(fixture.Store.UsageCheckpointDirectory, "active.tmp");
			await using FileStream activeWrite = new FileStream(active, FileMode.CreateNew, FileAccess.Write, FileShare.None, 4096, FileOptions.Asynchronous);
			await activeWrite.WriteAsync(new byte[100]);
			await activeWrite.FlushAsync();
			if (restart)
			{
				await using Fixture restarted = await Fixture.CreateAsync(root: fixture.Root, cleanup: false);
				Assert.AreEqual(17L, restarted.Usage.EstimatedBytes);
			}
			else
			{
				await fixture.Store.SaveUsageCheckpointsAsync(CancellationToken.None);
			}
			foreach (string path in abandoned)
			{
				Assert.IsFalse(File.Exists(path));
			}
			Assert.IsTrue(File.Exists(fresh));
			Assert.IsTrue(File.Exists(active));
			Assert.IsTrue(File.Exists(outside));
			CollectionAssert.AreEqual(saved, await File.ReadAllBytesAsync(retained));
			await using Fixture restored = await Fixture.CreateAsync(root: fixture.Root, cleanup: false);
			Assert.AreEqual(17L, restored.Usage.EstimatedBytes);
		}

		[TestMethod]
		public async Task TemporaryCleanupDoesNotMaskOriginalFailureAsync()
		{
			await using Fixture fixture = await Fixture.CreateAsync();
			IOException error = Assert.ThrowsExactly<IOException>(() =>
			{
				try
				{
					throw new IOException("original failure");
				}
				finally
				{
					FilesystemUsageCheckpoint.TryDeleteTemporaryFile(fixture.Store.UsageCheckpointDirectory);
				}
			});
			Assert.AreEqual("original failure", error.Message);
		}

		private static FilesystemUsageTracker CreateTracker(FilesystemUsageTrackingMode mode, Meter meter)
		{
			Mock<IOptionsMonitor<FilesystemSettings>> settings = new Mock<IOptionsMonitor<FilesystemSettings>>();
			settings.SetupGet(x => x.CurrentValue).Returns(new FilesystemSettings { UsageTracking = new FilesystemUsageTrackingSettings { Mode = mode } });
			return new FilesystemUsageTracker(settings.Object, meter);
		}

		private sealed class PausedStream : MemoryStream
		{
			internal TaskCompletionSource Copied { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			internal TaskCompletionSource Resume { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			internal PausedStream(byte[] bytes) : base(bytes) { }
			public override async Task CopyToAsync(Stream destination, int bufferSize, CancellationToken cancellationToken)
			{
				await base.CopyToAsync(destination, bufferSize, cancellationToken);
				await destination.FlushAsync(cancellationToken);
				Copied.TrySetResult();
				await Resume.Task.WaitAsync(cancellationToken);
			}
		}

		private sealed class FailingStream : MemoryStream
		{
			internal FailingStream(byte[] bytes) : base(bytes) { }
			public override async Task CopyToAsync(Stream destination, int bufferSize, CancellationToken cancellationToken)
			{
				await base.CopyToAsync(destination, bufferSize, cancellationToken);
				throw new IOException("Injected streaming failure");
			}
		}

		internal sealed class Fixture : IAsyncDisposable
		{
			private readonly ServiceProvider _provider;
			private readonly bool _cleanup;
			internal string Root { get; } = Path.Combine(Path.GetTempPath(), "FilesystemUsageTests", Guid.NewGuid().ToString("N"), "blobs");
			internal string Staging => Path.Combine(Path.GetDirectoryName(Root)!, "staging");
			internal FilesystemSettings Settings { get; }
			internal GCSettings GcSettings { get; } = new GCSettings { BlobCleanupServiceEnabled = true, RunFilesystemCleanup = true };
			internal Mock<INamespacePolicyResolver> Policies { get; } = new Mock<INamespacePolicyResolver>();
			internal FilesystemUsageTracker Tracker { get; }
			internal FileSystemStore Store { get; }
			internal FileStorageBackend Backend => Store.GetBackend(s_namespace);
			internal Meter Meter { get; } = new Meter("FilesystemUsageTests", Guid.NewGuid().ToString("N"));
			internal (long EstimatedBytes, bool HasCompleteBaseline) Usage => Tracker.GetUsage(s_namespace);

			internal Fixture(FilesystemUsageTrackingMode mode = FilesystemUsageTrackingMode.Observe, ILogger<FileSystemStore>? logger = null, string? root = null, bool cleanup = true, bool trailingRootSeparator = false, TimeProvider? timeProvider = null)
			{
				Root = root ?? Root;
				_cleanup = cleanup;
				Settings = new FilesystemSettings { RootDir = trailingRootSeparator ? Root + Path.DirectorySeparatorChar : Root, UsageTracking = new FilesystemUsageTrackingSettings { Mode = mode } };
				Mock<IOptionsMonitor<FilesystemSettings>> options = new Mock<IOptionsMonitor<FilesystemSettings>>();
				options.SetupGet(x => x.CurrentValue).Returns(Settings);
				ServiceCollection services = new ServiceCollection();
				services.AddLogging();
				services.AddSingleton(options.Object);
				services.AddSingleton(Meter);
				services.AddSingleton<FilesystemUsageTracker>(provider => ActivatorUtilities.CreateInstance<FilesystemUsageTracker>(provider));
				_provider = services.BuildServiceProvider();
				Tracker = _provider.GetRequiredService<FilesystemUsageTracker>();
				Policies.Setup(x => x.GetPoliciesForNs(It.IsAny<NamespaceId>())).Returns(new NamespacePolicy());
				Store = new FileSystemStore(options.Object, TracerProvider.Default.GetTracer("FilesystemUsageTests"), logger ?? NullLogger<FileSystemStore>.Instance, _provider, Policies.Object, Tracker, timeProvider);
				Directory.CreateDirectory(Staging);
			}

			internal static async Task<Fixture> CreateAsync(FilesystemUsageTrackingMode mode = FilesystemUsageTrackingMode.Observe, ILogger<FileSystemStore>? logger = null, string? root = null, bool cleanup = true, bool trailingRootSeparator = false)
			{
				Fixture fixture = new Fixture(mode, logger, root, cleanup, trailingRootSeparator);
				try
				{
					await fixture.Store.InitializeUsageTrackingAsync(CancellationToken.None);
					return fixture;
				}
				catch
				{
					await fixture.DisposeAsync();
					throw;
				}
			}

			internal async Task<FilesystemBufferedPayload> CreatePayloadAsync(byte[] bytes)
			{
				using FilesystemBufferedPayloadWriter writer = FilesystemBufferedPayloadWriter.Create(Staging, "test");
				await using (Stream stream = writer.GetWritableStream())
				{
					await stream.WriteAsync(bytes);
				}
				return writer.Done();
			}

			public async ValueTask DisposeAsync()
			{
				Store.Dispose();
				await _provider.DisposeAsync();
				Meter.Dispose();
				if (_cleanup)
				{
					Directory.Delete(Path.GetDirectoryName(Root)!, true);
				}
			}
		}
	}
}
