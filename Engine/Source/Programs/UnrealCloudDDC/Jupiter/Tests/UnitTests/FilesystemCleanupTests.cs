// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common;
using Jupiter.Implementation;
using Microsoft.Extensions.Logging;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;

namespace Jupiter.Tests.Unit
{
	[TestClass]
	public class FilesystemCleanupTests
	{
		private static readonly NamespaceId s_namespace = new NamespaceId("accounting");
		private static readonly TimeSpan s_testTimeout = TimeSpan.FromSeconds(10);

		[TestMethod]
		public async Task CleanupDispatchesNormalizedNamespaceOnlyOnceAsync()
		{
			await using FilesystemUsageTests.Fixture fixture = await FilesystemUsageTests.Fixture.CreateAsync(FilesystemUsageTrackingMode.Tracked);
			fixture.Settings.PerNamespaceGC = true;
			fixture.Settings.MaxSizeBytes = 20;
			fixture.Settings.TargetThresholdPercentage = 0.5;
			await fixture.Store.PutObjectAsync(s_namespace, new byte[10], new BlobId("0123456789012345678901234567890123456789"));
			await fixture.Store.PutObjectAsync(s_namespace, new byte[10], new BlobId("abcd456789012345678901234567890123456789"));
			Directory.CreateDirectory(Path.Combine(fixture.Root, s_namespace.ToString().ToUpperInvariant()));
			int matchingDirectories = Directory.EnumerateDirectories(fixture.Root).Count(path => String.Equals(Path.GetFileName(path), s_namespace.ToString(), StringComparison.OrdinalIgnoreCase));
			if (matchingDirectories != 2)
			{
				Assert.Inconclusive("This filesystem does not support case-distinct namespace directories.");
			}
			NamespaceId[] namespaces = await fixture.Store.ListNamespaces().ToArrayAsync();
			Assert.AreEqual(2, namespaces.Length);
			Assert.AreEqual(namespaces[0], namespaces[1]);
			fixture.Policies.Invocations.Clear();
			Assert.AreEqual(1UL, await fixture.Store.CleanupAsync());
			fixture.Policies.Verify(policies => policies.GetPoliciesForNs(s_namespace), Times.Once);
			Assert.AreEqual(10L, fixture.Usage.EstimatedBytes);
		}

		[TestMethod]
		public async Task NamespaceFailureDoesNotCancelCleanupAlreadyRunningAsync()
		{
			Mock<ILogger<FileSystemStore>> logger = new Mock<ILogger<FileSystemStore>>();
			await using FilesystemUsageTests.Fixture fixture = await FilesystemUsageTests.Fixture.CreateAsync(FilesystemUsageTrackingMode.Tracked, logger.Object);
			fixture.Settings.PerNamespaceGC = true;
			fixture.Settings.MaxParallelCleanups = 2;
			fixture.Settings.MaxSizeBytes = 10;
			fixture.Settings.TargetThresholdPercentage = 0;
			NamespaceId invalid = new NamespaceId("invalid-policy");
			BlobId blob = new BlobId("0123456789012345678901234567890123456789");
			await fixture.Store.PutObjectAsync(s_namespace, new byte[10], blob);
			await fixture.Store.PutObjectAsync(invalid, new byte[10], blob);
			using ManualResetEventSlim scanStarted = new ManualResetEventSlim();
			using ManualResetEventSlim resume = new ManualResetEventSlim();
			TaskCompletionSource failureStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			fixture.Policies.Setup(policies => policies.GetPoliciesForNs(invalid)).Returns(() =>
			{
				scanStarted.Wait();
				failureStarted.TrySetResult();
				throw new InvalidOperationException("No matching namespace policy.");
			});
			logger.Setup(log => log.Log(It.IsAny<LogLevel>(), It.IsAny<EventId>(), It.IsAny<It.IsAnyType>(), It.IsAny<Exception?>(), It.IsAny<Func<It.IsAnyType, Exception?, string>>()))
				.Callback(new InvocationAction(invocation =>
				{
					if (invocation.Arguments[2].ToString()!.StartsWith("Filesystem cleanup scanning.", StringComparison.Ordinal))
					{
						scanStarted.Set();
						resume.Wait();
					}
				}));
			Task<ulong> cleanup = Task.Run(() => fixture.Store.CleanupAsync());
			try
			{
				await failureStarted.Task.WaitAsync(s_testTimeout);
				await Assert.ThrowsExactlyAsync<TimeoutException>(() => cleanup.WaitAsync(TimeSpan.FromMilliseconds(100)));
			}
			finally
			{
				scanStarted.Set();
				resume.Set();
				await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => cleanup);
			}
			Assert.IsFalse(FileSystemStore.GetFilesystemPath(fixture.Root, s_namespace, blob).Exists, "The healthy namespace must finish despite the sibling failure.");
			Assert.IsTrue(FileSystemStore.GetFilesystemPath(fixture.Root, invalid, blob).Exists);
			Assert.AreEqual(0L, fixture.Usage.EstimatedBytes);
		}

		[TestMethod]
		[DataRow(FilesystemUsageTrackingMode.Tracked)]
		[DataRow(FilesystemUsageTrackingMode.Legacy)]
		public async Task CleanupDeletesAnotherNamespaceWhileOneScanIsBlockedAsync(FilesystemUsageTrackingMode mode)
		{
			Mock<ILogger<FileSystemStore>> logger = new Mock<ILogger<FileSystemStore>>();
			await using FilesystemUsageTests.Fixture fixture = await FilesystemUsageTests.Fixture.CreateAsync(mode, logger.Object);
			fixture.Settings.PerNamespaceGC = true;
			fixture.Settings.MaxParallelCleanups = 2;
			fixture.Settings.MaxSizeBytes = 10;
			fixture.Settings.TargetThresholdPercentage = 0;
			BlobId blob = new BlobId("0123456789012345678901234567890123456789");
			NamespaceId other = new NamespaceId("other");
			await fixture.Store.PutObjectAsync(s_namespace, new byte[10], blob);
			await fixture.Store.PutObjectAsync(other, new byte[10], blob);
			TaskCompletionSource scanBlocked = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource anotherDeleted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			using ManualResetEventSlim resume = new ManualResetEventSlim();
			int scansStarted = 0;
			logger.Setup(log => log.Log(It.IsAny<LogLevel>(), It.IsAny<EventId>(), It.IsAny<It.IsAnyType>(), It.IsAny<Exception?>(), It.IsAny<Func<It.IsAnyType, Exception?, string>>()))
				.Callback(new InvocationAction(invocation =>
				{
					string message = invocation.Arguments[2].ToString()!;
					if (message.StartsWith("Filesystem cleanup scanning.", StringComparison.Ordinal) && Interlocked.Increment(ref scansStarted) == 1)
					{
						scanBlocked.SetResult();
						resume.Wait();
					}
					else if (message.StartsWith("Filesystem cleanup first deletion.", StringComparison.Ordinal))
					{
						anotherDeleted.TrySetResult();
					}
				}));
			Task<ulong> cleanup = Task.Run(() => fixture.Store.CleanupAsync());
			try
			{
				await scanBlocked.Task.WaitAsync(s_testTimeout);
				await anotherDeleted.Task.WaitAsync(s_testTimeout);
				Assert.IsFalse(cleanup.IsCompleted, "The cleanup must join the blocked namespace before returning.");
			}
			finally
			{
				resume.Set();
				await cleanup;
			}
			Assert.AreEqual(2UL, await cleanup);
			Assert.AreEqual(0L, await fixture.Store.CalculateDiskSpaceUsedAsync(forceScan: true));
			if (mode == FilesystemUsageTrackingMode.Tracked)
			{
				Assert.AreEqual(0L, fixture.Tracker.GetUsage(s_namespace).EstimatedBytes);
				Assert.AreEqual(0L, fixture.Tracker.GetUsage(other).EstimatedBytes);
			}
		}

		[TestMethod]
		[DataRow(1, false)]
		[DataRow(2, false)]
		[DataRow(2, true)]
		public async Task CleanupHonorsConcurrencyLimitAndJoinsCancelledWorkersAsync(int parallelism, bool cancel)
		{
			Mock<ILogger<FileSystemStore>> logger = new Mock<ILogger<FileSystemStore>>();
			await using FilesystemUsageTests.Fixture fixture = await FilesystemUsageTests.Fixture.CreateAsync(FilesystemUsageTrackingMode.Tracked, logger.Object);
			fixture.Settings.PerNamespaceGC = true;
			fixture.Settings.MaxParallelCleanups = parallelism;
			fixture.Settings.MaxSizeBytes = 10;
			fixture.Settings.TargetThresholdPercentage = 0;
			BlobId blob = new BlobId("0123456789012345678901234567890123456789");
			for (int index = 0; index < 6; index++)
			{
				await fixture.Store.PutObjectAsync(new NamespaceId("cleanup-" + index.ToString(CultureInfo.InvariantCulture)), new byte[10], blob);
			}
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			using ManualResetEventSlim resume = new ManualResetEventSlim();
			TaskCompletionSource workersBlocked = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int activeCleanups = 0;
			fixture.Policies.Setup(policies => policies.GetPoliciesForNs(It.IsAny<NamespaceId>())).Returns(() =>
			{
				int active = Interlocked.Increment(ref activeCleanups);
				Assert.IsTrue(active <= parallelism, "Cleanup exceeded the configured namespace concurrency.");
				if (active == parallelism)
				{
					workersBlocked.TrySetResult();
				}
				// Policy lookup starts namespace cleanup, before either estimated or scanned sizing.
				resume.Wait();
				return new NamespacePolicy();
			});
			logger.Setup(log => log.Log(It.IsAny<LogLevel>(), It.IsAny<EventId>(), It.IsAny<It.IsAnyType>(), It.IsAny<Exception?>(), It.IsAny<Func<It.IsAnyType, Exception?, string>>()))
				.Callback(new InvocationAction(invocation =>
				{
					string message = invocation.Arguments[2].ToString()!;
					if (message.StartsWith("Filesystem cleanup scan finished.", StringComparison.Ordinal))
					{
						Interlocked.Decrement(ref activeCleanups);
					}
				}));
			Task<ulong> cleanup = Task.Run(() => fixture.Store.CleanupAsync(cancellation.Token));
			Task<int> activeAtCompletion = cleanup.ContinueWith(_ => Volatile.Read(ref activeCleanups), CancellationToken.None,
				TaskContinuationOptions.ExecuteSynchronously, TaskScheduler.Default);
			try
			{
				await workersBlocked.Task.WaitAsync(s_testTimeout);
				if (cancel)
				{
					await cancellation.CancelAsync();
				}
				Assert.IsFalse(cleanup.IsCompleted, "Cancellation must not abandon workers that are still running.");
			}
			finally
			{
				resume.Set();
				try
				{
					await cleanup;
				}
				catch (OperationCanceledException) when (cancel)
				{
				}
			}
			Assert.AreEqual(0, await activeAtCompletion, "Cleanup completed before all namespace workers finished.");
			if (cancel)
			{
				Assert.IsTrue(cleanup.IsCanceled);
				Assert.AreEqual(60L, await fixture.Store.CalculateDiskSpaceUsedAsync(forceScan: true));
			}
			else
			{
				Assert.AreEqual(6UL, await cleanup);
				Assert.AreEqual(0L, await fixture.Store.CalculateDiskSpaceUsedAsync(forceScan: true));
			}
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task EnumerationVisitsEveryFileAndVariesBothPrefixLevelsAsync(bool perNamespace)
		{
			await using FilesystemUsageTests.Fixture fixture = await FilesystemUsageTests.Fixture.CreateAsync();
			List<string> expected = new List<string>();
			for (int first = 0; first < 8; first++)
			{
				for (int second = 0; second < 8; second++)
				{
					BlobId blob = new BlobId(first.ToString("x2", CultureInfo.InvariantCulture) + second.ToString("x2", CultureInfo.InvariantCulture) + new string('0', 36));
					await fixture.Store.PutObjectAsync(s_namespace, new byte[1], blob);
					expected.Add(FileSystemStore.GetFilesystemPath(fixture.Root, s_namespace, blob).FullName);
				}
			}

			HashSet<string> firstOrders = new HashSet<string>();
			HashSet<string> secondOrders = new HashSet<string>();
			for (int sweep = 0; sweep < 8; sweep++)
			{
				FileInfo[] files = fixture.Store.GetObjectsOlderThen(DateTime.MaxValue, perNamespace ? s_namespace : null).ToArray();
				CollectionAssert.AreEquivalent(expected, files.Select(file => file.FullName).ToArray());
				firstOrders.Add(String.Join(',', files.Select(file => file.Name.Substring(0, 2)).Distinct()));
				secondOrders.Add(String.Join(',', files.Where(file => file.Name.StartsWith("00", StringComparison.Ordinal)).Select(file => file.Name.Substring(2, 2))));
			}
			// Compare entire permutations over several sweeps, rather than requiring the first prefix to change.
			Assert.IsTrue(firstOrders.Count > 1);
			Assert.IsTrue(secondOrders.Count > 1);
		}

		[TestMethod]
		public async Task EnumerationDoesNotReadAheadIntoOtherDirectoriesAsync()
		{
			await using FilesystemUsageTests.Fixture fixture = await FilesystemUsageTests.Fixture.CreateAsync();
			string namespaceRoot = Path.Combine(fixture.Root, s_namespace.ToString());
			Directory.CreateDirectory(namespaceRoot);
			string early = Path.Combine(namespaceRoot, "abandoned-upload");
			await File.WriteAllBytesAsync(early, new byte[1]);
			BlobId blob = new BlobId("0123456789012345678901234567890123456789");
			FileInfo later = FileSystemStore.GetFilesystemPath(fixture.Root, s_namespace, blob);
			later.Directory!.Create();
			using IEnumerator<FileInfo> files = fixture.Store.GetObjectsOlderThen(DateTime.MaxValue, s_namespace).GetEnumerator();
			Assert.IsTrue(files.MoveNext());
			Assert.AreEqual(early, files.Current.FullName);
			await fixture.Store.PutObjectAsync(s_namespace, new byte[1], blob);
			Assert.IsTrue(files.MoveNext(), "The child directory should only be read when enumeration resumes.");
			Assert.AreEqual(later.FullName, files.Current.FullName);
			Assert.IsFalse(files.MoveNext());
		}

		[TestMethod]
		public async Task CancellationIsObservedWhenRemainingFilesDoNotMatchAsync()
		{
			await using FilesystemUsageTests.Fixture fixture = await FilesystemUsageTests.Fixture.CreateAsync();
			BlobId blob = new BlobId("0123456789012345678901234567890123456789");
			await fixture.Store.PutObjectAsync(s_namespace, new byte[1], blob);
			File.SetLastWriteTimeUtc(FileSystemStore.GetFilesystemPath(fixture.Root, s_namespace, blob).FullName, DateTime.UtcNow);
			string early = Path.Combine(fixture.Root, s_namespace.ToString(), "abandoned-upload");
			await File.WriteAllBytesAsync(early, new byte[1]);
			File.SetLastWriteTimeUtc(early, DateTime.UnixEpoch);
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			using IEnumerator<FileInfo> files = fixture.Store.GetObjectsOlderThen(DateTime.Now.AddDays(-1), s_namespace, cancellation.Token).GetEnumerator();
			Assert.IsTrue(files.MoveNext());
			Assert.AreEqual(early, files.Current.FullName);
			await cancellation.CancelAsync();
			Assert.ThrowsExactly<OperationCanceledException>(() => files.MoveNext());
		}

		[TestMethod]
		public async Task EnumerationToleratesDisappearingPrefixAsync()
		{
			await using FilesystemUsageTests.Fixture fixture = await FilesystemUsageTests.Fixture.CreateAsync();
			BlobId first = new BlobId("0123456789012345678901234567890123456789");
			BlobId second = new BlobId("abcd456789012345678901234567890123456789");
			await fixture.Store.PutObjectAsync(s_namespace, new byte[1], first);
			await fixture.Store.PutObjectAsync(s_namespace, new byte[1], second);
			using IEnumerator<FileInfo> files = fixture.Store.GetObjectsOlderThen(DateTime.MaxValue, s_namespace).GetEnumerator();
			Assert.IsTrue(files.MoveNext());
			BlobId remaining = files.Current.Name.Equals(first.ToString(), StringComparison.OrdinalIgnoreCase) ? second : first;
			Directory.Delete(FileSystemStore.GetFilesystemPath(fixture.Root, s_namespace, remaining).Directory!.Parent!.FullName, true);
			Assert.IsFalse(files.MoveNext());
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task CleanupReportsEmptyCutoffAndFirstSuccessfulDeletionAsync(bool perNamespace)
		{
			Mock<ILogger<FileSystemStore>> logger = new Mock<ILogger<FileSystemStore>>();
			await using FilesystemUsageTests.Fixture fixture = await FilesystemUsageTests.Fixture.CreateAsync(logger: logger.Object);
			fixture.Settings.PerNamespaceGC = perNamespace;
			fixture.Settings.MaxSizeBytes = 100;
			fixture.Settings.TriggerThresholdPercentage = 1;
			fixture.Settings.TargetThresholdPercentage = 0.5;
			BlobId old = new BlobId("0123456789012345678901234567890123456789");
			BlobId recent = new BlobId("abcd456789012345678901234567890123456789");
			await fixture.Store.PutObjectAsync(s_namespace, new byte[60], old);
			await fixture.Store.PutObjectAsync(s_namespace, new byte[40], recent);
			File.SetLastWriteTimeUtc(FileSystemStore.GetFilesystemPath(fixture.Root, s_namespace, old).FullName, DateTime.UtcNow.AddDays(-8));
			File.SetLastWriteTimeUtc(FileSystemStore.GetFilesystemPath(fixture.Root, s_namespace, recent).FullName, DateTime.UtcNow);

			Assert.AreEqual(1UL, await fixture.Store.CleanupAsync());
			Assert.IsTrue(FileSystemStore.GetFilesystemPath(fixture.Root, s_namespace, recent).Exists);
			Dictionary<string, object?>[] scans = GetLogs(logger, "Filesystem cleanup scan finished.");
			Assert.AreEqual(2, scans.Length);
			Assert.AreEqual(2L, scans[0]["FilesScanned"]);
			Assert.AreEqual(0UL, scans[0]["FilesDeleted"]);
			Assert.AreEqual(0L, scans[0]["BytesDeleted"]);
			Assert.AreEqual(1UL, scans[1]["FilesDeleted"]);
			Assert.AreEqual(60L, scans[1]["BytesDeleted"]);
			Assert.IsTrue((double)scans[1]["ScanSeconds"]! >= 0);
			Dictionary<string, object?> firstDeletion = GetLogs(logger, "Filesystem cleanup first deletion.").Single();
			Assert.AreEqual(scans[1]["Cutoff"], firstDeletion["Cutoff"]);
			Assert.AreEqual(scans[1]["FilesScanned"], firstDeletion["FilesScanned"]);
			Assert.IsTrue((double)firstDeletion["FirstDeletionSeconds"]! >= 0);
		}

		[TestMethod]
		public async Task CleanupStopsScanningAsSoonAsTargetIsReachedAsync()
		{
			Mock<ILogger<FileSystemStore>> logger = new Mock<ILogger<FileSystemStore>>();
			await using FilesystemUsageTests.Fixture fixture = await FilesystemUsageTests.Fixture.CreateAsync(logger: logger.Object);
			fixture.Settings.MaxSizeBytes = 160;
			fixture.Settings.TriggerThresholdPercentage = 1;
			fixture.Settings.TargetThresholdPercentage = 15d / 16;
			for (int prefix = 0; prefix < 16; prefix++)
			{
				BlobId blob = new BlobId(prefix.ToString("x4", CultureInfo.InvariantCulture) + new string('0', 36));
				await fixture.Store.PutObjectAsync(s_namespace, new byte[10], blob);
			}
			Assert.AreEqual(1UL, await fixture.Store.CleanupAsync());
			Dictionary<string, object?> scan = GetLogs(logger, "Filesystem cleanup scan finished.").Single();
			Assert.AreEqual(1L, scan["FilesScanned"]);
			Assert.AreEqual(1UL, scan["FilesDeleted"]);
			Assert.AreEqual(10L, scan["BytesDeleted"]);
			Assert.AreEqual(150L, await fixture.Store.CalculateDiskSpaceUsedAsync());
		}

		private static Dictionary<string, object?>[] GetLogs(Mock<ILogger<FileSystemStore>> logger, string prefix)
		{
			return logger.Invocations.Where(invocation => invocation.Method.Name == "Log" && invocation.Arguments[2].ToString()!.StartsWith(prefix, StringComparison.Ordinal))
				.Select(invocation => ((IEnumerable<KeyValuePair<string, object?>>)invocation.Arguments[2]).ToDictionary(pair => pair.Key, pair => pair.Value)).ToArray();
		}
	}
}
