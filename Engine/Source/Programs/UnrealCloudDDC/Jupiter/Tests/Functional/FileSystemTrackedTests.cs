// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common;
using Jupiter.Implementation;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Jupiter.FunctionalTests.Storage
{
	[TestClass]
	public class FileSystemTrackedTests : StorageTests
	{
		private readonly string _root = Path.Combine(Path.GetTempPath(), "FilesystemTrackedTests", Guid.NewGuid().ToString("N"));

		protected override IEnumerable<KeyValuePair<string, string?>> GetSettings() => new Dictionary<string, string?>
		{
			["UnrealCloudDDC:StorageImplementations:0"] = "FileSystem",
			["Filesystem:RootDir"] = _root,
			["Filesystem:UsageTracking:Mode"] = "Tracked",
			["GC:BlobCleanupServiceEnabled"] = "false",
			["GC:RunFilesystemCleanup"] = "false"
		};

		protected override async Task Seed(IServiceProvider serverServices)
		{
			FileSystemStore store = serverServices.GetRequiredService<FileSystemStore>();
			await store.PutObjectAsync(TestNamespaceName, Encoding.ASCII.GetBytes(SmallFileContents), SmallFileHash);
			await store.PutObjectAsync(TestNamespaceName, Encoding.ASCII.GetBytes(AnotherFileContents), AnotherFileHash);
			await store.PutObjectAsync(TestNamespaceName, Encoding.ASCII.GetBytes(DeletableFileContents), DeleteFileHash);
			await store.PutObjectAsync(TestNamespaceName, Encoding.ASCII.GetBytes(OldFileContents), OldBlobFileHash);
			File.SetLastWriteTimeUtc(FileSystemStore.GetFilesystemPath(_root, TestNamespaceName, OldBlobFileHash).FullName, DateTime.UtcNow.AddDays(-7));
		}

		protected override async Task Teardown(IServiceProvider serverServices)
		{
			await serverServices.GetRequiredService<BlobCleanupService>().StopAsync(CancellationToken.None);
			Directory.Delete(_root, true);
		}

		[TestMethod]
		public async Task HttpPublicationsDriveEstimatedGcAsync()
		{
			IServiceProvider services = Server!.Services;
			FileSystemStore store = services.GetRequiredService<FileSystemStore>();
			await store.DeleteNamespaceAsync(TestNamespaceName);
			services.GetRequiredService<IOptionsMonitor<FilesystemSettings>>().CurrentValue.MaxSizeBytes = 1000;
			for (int index = 0; index < 10; index++)
			{
				byte[] bytes = new byte[100];
				bytes[0] = (byte)index;
				BlobId blob = BlobId.FromBlob(bytes);
				using ByteArrayContent content = new ByteArrayContent(bytes);
				content.Headers.ContentType = new MediaTypeHeaderValue("application/octet-stream");
				using HttpResponseMessage response = await HttpClient!.PutAsync(new Uri($"api/v1/s/{TestNamespaceName}/{blob}", UriKind.Relative), content);
				response.EnsureSuccessStatusCode();
				File.SetLastWriteTimeUtc(FileSystemStore.GetFilesystemPath(_root, TestNamespaceName, blob).FullName, DateTime.UtcNow.AddDays(-30));
			}
			FilesystemUsageTracker tracker = services.GetRequiredService<FilesystemUsageTracker>();
			Assert.AreEqual(1000L, tracker.GetUsage(TestNamespaceName).EstimatedBytes);
			Assert.IsTrue(tracker.GetUsage(TestNamespaceName).HasCompleteBaseline);
			Assert.AreEqual(2UL, await store.CleanupInternalAsync());
			Assert.AreEqual(800L, tracker.GetUsage(TestNamespaceName).EstimatedBytes);
			Assert.AreEqual(800L, await store.CalculateDiskSpaceUsedAsync(forceScan: true));
		}

		[TestMethod]
		public async Task UnknownNamespaceGetsFallbackGcWithoutObserveAsync()
		{
			IServiceProvider services = Server!.Services;
			await services.GetRequiredService<BlobCleanupService>().StopAsync(CancellationToken.None);
			FileSystemStore store = services.GetRequiredService<FileSystemStore>();
			NamespaceId cold = new NamespaceId("cold");
			services.GetRequiredService<IOptionsMonitor<FilesystemSettings>>().CurrentValue.MaxSizeBytes = 1000;
			for (int index = 0; index < 10; index++)
			{
				byte[] bytes = new byte[100];
				bytes[0] = (byte)index;
				FileInfo file = FileSystemStore.GetFilesystemPath(_root, cold, BlobId.FromBlob(bytes));
				file.Directory!.Create();
				await File.WriteAllBytesAsync(file.FullName, bytes);
				File.SetLastWriteTimeUtc(file.FullName, DateTime.UtcNow.AddDays(-30));
			}
			FilesystemUsageTracker tracker = services.GetRequiredService<FilesystemUsageTracker>();
			Assert.AreEqual((0L, false), tracker.GetUsage(cold));
			Assert.IsTrue(await store.CleanupInternalAsync() > 0);
			Assert.IsTrue(await store.CalculateDiskSpaceUsedAsync(forceScan: true) <= 850);
			Assert.IsFalse(tracker.GetUsage(cold).HasCompleteBaseline);
		}
	}
}
