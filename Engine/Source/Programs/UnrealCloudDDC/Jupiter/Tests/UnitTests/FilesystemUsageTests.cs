// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Diagnostics.Metrics;
using System.Globalization;
using System.IO;
using System.Linq;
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
			usage.Record(-17);
			// Repeated registration must not overwrite reports with a later baseline assumption.
			Assert.AreSame(usage, tracker.RegisterNamespace(s_namespace, knownEmpty: true));
			Assert.AreEqual(-17L, tracker.GetUsage(s_namespace).EstimatedBytes);
			Assert.IsFalse(tracker.GetUsage(s_namespace).HasCompleteBaseline);
			usage.Reset(knownEmpty: true);
			usage.Record(29);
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
			await using Fixture fixture = new Fixture();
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
			await using Fixture fixture = new Fixture();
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
			await using Fixture fixture = new Fixture();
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
			await using Fixture fixture = new Fixture();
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
				Assert.AreEqual(1, Directory.GetFiles(fixture.Root, "*", SearchOption.AllDirectories).Length);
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
			await using Fixture fixture = new Fixture();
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
			await using Fixture fixture = new Fixture();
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
		public async Task BufferedReplacementWhileReadingAccountsThePublishedFileAsync()
		{
			await using Fixture fixture = new Fixture();
			await fixture.Store.PutObjectAsync(s_namespace, new byte[17], s_blob);
			await using BlobContents original = await fixture.Store.GetObjectAsync(s_namespace, s_blob, LastAccessTrackingFlags.DoTracking);
			using FilesystemBufferedPayload payload = await fixture.CreatePayloadAsync(new byte[29]);
			await fixture.Store.MoveBufferedPayloadAsync(s_namespace, s_blob, payload, CancellationToken.None);
			long expected = OperatingSystem.IsWindows() ? 17 : 29;
			Assert.AreEqual(expected, fixture.Usage.EstimatedBytes);
			Assert.AreEqual(expected, await fixture.Store.CalculateDiskSpaceUsedAsync());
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
			await using Fixture fixture = new Fixture();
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
				Assert.AreEqual(1, Directory.GetFiles(fixture.Root, "*", SearchOption.AllDirectories).Length);
			}
			finally
			{
				Directory.Delete(staging, true);
			}
		}

		[TestMethod]
		public async Task OpenReaderSurvivesEvictionOrPreventsUnlinkAsync()
		{
			await using Fixture fixture = new Fixture();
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
			await using Fixture fixture = new Fixture();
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
			await using Fixture fixture = new Fixture();
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			await using PausedStream source = new PausedStream(new byte[31]);
			Task upload = fixture.Store.PutObjectAsync(s_namespace, source, s_blob, cancellation.Token);
			try
			{
				await source.Copied.Task.WaitAsync(TimeSpan.FromSeconds(10));
				await cancellation.CancelAsync();
				await Assert.ThrowsAsync<OperationCanceledException>(() => upload.WaitAsync(s_testTimeout));
				Assert.AreEqual(0L, fixture.Usage.EstimatedBytes);
				Assert.AreEqual(0, Directory.GetFiles(fixture.Root, "*", SearchOption.AllDirectories).Length);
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
			await using Fixture fixture = new Fixture();
			await using FailingStream source = new FailingStream(new byte[31]);
			await Assert.ThrowsExactlyAsync<IOException>(() => fixture.Store.PutObjectAsync(s_namespace, source, s_blob));
			Assert.AreEqual(0L, fixture.Usage.EstimatedBytes);
			Assert.AreEqual(0, Directory.GetFiles(fixture.Root, "*", SearchOption.AllDirectories).Length);
		}

		[TestMethod]
		[Timeout(60000)]
		public async Task NamespaceDeletionDuringUploadUsesFilesystemOutcomeAsync()
		{
			await using Fixture fixture = new Fixture();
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
			await using Fixture fixture = new Fixture();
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
			await using Fixture fixture = new Fixture();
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
			await using Fixture fixture = new Fixture();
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
			await using Fixture fixture = new Fixture();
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
			await using Fixture fixture = new Fixture();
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
			await using Fixture fixture = new Fixture(mode);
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
			await using Fixture fixture = new Fixture(mode, logger.Object);
			fixture.Settings.PerNamespaceGC = perNamespace;
			fixture.Settings.MaxSizeBytes = 20;
			await using PausedStream source = new PausedStream(new byte[31]);
			Task upload = fixture.Store.PutObjectAsync(s_namespace, source, s_blob);
			try
			{
				await source.Copied.Task.WaitAsync(s_testTimeout);
				string temporary = Directory.GetFiles(fixture.Root, "*", SearchOption.AllDirectories).Single();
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
			await using Fixture fixture = new Fixture();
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
			await using Fixture fixture = new Fixture();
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
			await using Fixture fixture = new Fixture();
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
			listener.SetMeasurementEventCallback<long>((_, value, _, _) => bytes = value);
			listener.SetMeasurementEventCallback<double>((_, value, _, _) => coverage = value);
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
			await using Fixture fixture = new Fixture(FilesystemUsageTrackingMode.Legacy);
			fixture.Settings.UsageTracking.Mode = FilesystemUsageTrackingMode.Observe;
			await fixture.Store.PutObjectAsync(s_namespace, new byte[17], s_blob);
			Assert.AreEqual(0L, fixture.Usage.EstimatedBytes);
			Assert.IsFalse(fixture.Usage.HasCompleteBaseline);
			Assert.AreEqual(17L, await fixture.Store.CalculateDiskSpaceUsedAsync());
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

		private sealed class Fixture : IAsyncDisposable
		{
			private readonly ServiceProvider _provider;
			internal string Root { get; } = Path.Combine(Path.GetTempPath(), "FilesystemUsageTests", Guid.NewGuid().ToString("N"), "blobs");
			internal string Staging => Path.Combine(Path.GetDirectoryName(Root)!, "staging");
			internal FilesystemSettings Settings { get; }
			internal FilesystemUsageTracker Tracker { get; }
			internal FileSystemStore Store { get; }
			internal FileStorageBackend Backend => Store.GetBackend(s_namespace);
			internal Meter Meter { get; } = new Meter("FilesystemUsageTests", Guid.NewGuid().ToString("N"));
			internal (long EstimatedBytes, bool HasCompleteBaseline) Usage => Tracker.GetUsage(s_namespace);

			internal Fixture(FilesystemUsageTrackingMode mode = FilesystemUsageTrackingMode.Observe, ILogger<FileSystemStore>? logger = null)
			{
				Settings = new FilesystemSettings { RootDir = Root, UsageTracking = new FilesystemUsageTrackingSettings { Mode = mode } };
				Mock<IOptionsMonitor<FilesystemSettings>> options = new Mock<IOptionsMonitor<FilesystemSettings>>();
				options.SetupGet(x => x.CurrentValue).Returns(Settings);
				ServiceCollection services = new ServiceCollection();
				services.AddLogging();
				services.AddSingleton(options.Object);
				services.AddSingleton(Meter);
				services.AddSingleton<FilesystemUsageTracker>(provider => ActivatorUtilities.CreateInstance<FilesystemUsageTracker>(provider));
				_provider = services.BuildServiceProvider();
				Tracker = _provider.GetRequiredService<FilesystemUsageTracker>();
				Mock<INamespacePolicyResolver> policies = new Mock<INamespacePolicyResolver>();
				policies.Setup(x => x.GetPoliciesForNs(It.IsAny<NamespaceId>())).Returns(new NamespacePolicy());
				Store = new FileSystemStore(options.Object, TracerProvider.Default.GetTracer("FilesystemUsageTests"), logger ?? NullLogger<FileSystemStore>.Instance, _provider, policies.Object, Tracker);
				Directory.CreateDirectory(Staging);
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
				Directory.Delete(Path.GetDirectoryName(Root)!, true);
			}
		}
	}
}
