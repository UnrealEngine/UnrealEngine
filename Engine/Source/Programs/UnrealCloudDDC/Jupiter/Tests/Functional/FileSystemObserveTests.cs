// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net.Http;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common.Implementation;
using Jupiter.Implementation;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;

namespace Jupiter.FunctionalTests.Storage
{
	/// <summary>Run the filesystem HTTP and GC regressions with mutation accounting enabled.</summary>
	[TestClass]
	public class FileSystemObserveTests : FileSystemStoreTests
	{
		protected override IEnumerable<KeyValuePair<string, string?>> GetSettings()
		{
			return base.GetSettings().Append(new KeyValuePair<string, string?>("Filesystem:UsageTracking:Mode", "Observe"));
		}

		protected override async Task Teardown(IServiceProvider provider)
		{
			using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(10));
			BlobCleanupService service = provider.GetRequiredService<BlobCleanupService>();
			await service.StopAsync(timeout.Token);
			await base.Teardown(provider);
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task BufferedReadThroughPublishesAndReturnsLocalContentsAsync(bool nginxRedirect)
		{
			IServiceProvider services = Server!.Services;
			FileSystemStore filesystem = services.GetRequiredService<FileSystemStore>();
			await services.GetRequiredService<BlobCleanupService>().StopAsync(CancellationToken.None);
			FilesystemUsageTracker tracker = services.GetRequiredService<FilesystemUsageTracker>();
			long bytesBeforePublication = tracker.GetUsage(TestNamespaceName).EstimatedBytes;
			BlobService blobService = (BlobService)services.GetRequiredService<IBlobService>();
			services.GetRequiredService<IOptionsMonitor<NginxSettings>>().CurrentValue.UseNginxRedirect = nginxRedirect;
			byte[] bytes = new byte[37];
			BlobId blob = BlobId.FromBlob(bytes);
			string staging = Path.Combine(Path.GetTempPath(), "FilesystemReadThrough", Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(staging);
			try
			{
				using FilesystemBufferedPayloadWriter writer = FilesystemBufferedPayloadWriter.Create(staging, "test");
				await using (Stream stream = writer.GetWritableStream())
				{
					await stream.WriteAsync(bytes);
				}
				using FilesystemBufferedPayload payload = writer.Done();
				await using BlobContents backingContents = new BlobContents(payload);
				Mock<IBlobStore> backingStore = new Mock<IBlobStore>();
				backingStore.Setup(store => store.GetObjectAsync(TestNamespaceName, blob, It.IsAny<LastAccessTrackingFlags>(), It.IsAny<bool>(), It.IsAny<CancellationToken>())).ReturnsAsync(backingContents);
				blobService.BlobStore = new IBlobStore[] { filesystem, backingStore.Object };
				using HttpRequestMessage request = new HttpRequestMessage(HttpMethod.Get, new Uri($"api/v1/blobs/{TestNamespaceName}/{blob}", UriKind.Relative));
				if (nginxRedirect)
				{
					request.Headers.Add("X-Jupiter-XAccel-Supported", "true");
				}
				using HttpResponseMessage response = await HttpClient!.SendAsync(request);
				response.EnsureSuccessStatusCode();
				if (nginxRedirect)
				{
					string relativePath = FileSystemStore.GetFilesystemPath(blob).Replace(Path.DirectorySeparatorChar, '/');
					Assert.AreEqual($"/nginx-blobs/{TestNamespaceName}/{relativePath}", response.Headers.GetValues("X-Accel-Redirect").Single());
				}
				else
				{
					CollectionAssert.AreEqual(bytes, await response.Content.ReadAsByteArrayAsync());
				}
				Assert.AreEqual(bytesBeforePublication + bytes.LongLength, tracker.GetUsage(TestNamespaceName).EstimatedBytes);
				Assert.IsFalse(File.Exists(payload.TempFile.FullName));
				backingStore.Verify(store => store.GetObjectAsync(TestNamespaceName, blob, It.IsAny<LastAccessTrackingFlags>(), It.IsAny<bool>(), It.IsAny<CancellationToken>()), Times.Once);
			}
			finally
			{
				Directory.Delete(staging, true);
			}
		}
	}
}
