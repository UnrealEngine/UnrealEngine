// Copyright Epic Games, Inc. All Rights Reserved.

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
