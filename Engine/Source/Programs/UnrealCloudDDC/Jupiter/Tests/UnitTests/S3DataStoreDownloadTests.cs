// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Net;
using System.Threading;
using System.Threading.Tasks;
using Amazon.S3;
using Amazon.S3.Model;
using Jupiter.Common;
using Jupiter.Common.Implementation;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry.Trace;

namespace Jupiter.Tests.Unit;

[TestClass]
public class S3DataStoreDownloadTests
{
	[TestMethod]
	public async Task MissingKeyReturnsFalseAsync()
	{
		using DownloadFixture fixture = new();
		fixture.FailWith(new AmazonS3Exception("Missing key") { ErrorCode = "NoSuchKey", StatusCode = HttpStatusCode.NotFound });

		Assert.IsFalse(await fixture.Store.GetFileAsync(new KeyspaceId("pool"), "segment.bulk", fixture.Destination, CancellationToken.None));
		Assert.IsFalse(fixture.Destination.Exists);
	}

	[TestMethod]
	[DataRow("NoSuchBucket", HttpStatusCode.NotFound)]
	[DataRow("AccessDenied", HttpStatusCode.Forbidden)]
	public async Task StorageErrorsAreNotReportedAsMissingKeysAsync(string errorCode, HttpStatusCode statusCode)
	{
		using DownloadFixture fixture = new();
		AmazonS3Exception failure = new("Storage failure") { ErrorCode = errorCode, StatusCode = statusCode };
		fixture.FailWith(failure);

		AmazonS3Exception exception = await Assert.ThrowsExactlyAsync<AmazonS3Exception>(() =>
			fixture.Store.GetFileAsync(new KeyspaceId("pool"), "segment.bulk", fixture.Destination, CancellationToken.None));

		Assert.AreSame(failure, exception);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task RetryDisposesPartialDownloadAndPreservesDestinationUntilSuccessAsync(bool partialStream)
	{
		using DownloadFixture fixture = new();
		await File.WriteAllBytesAsync(fixture.Destination.FullName, new byte[] { 9 });
		using FailedDownloadStream failed = new(DataStoreS3RetryTests.Throttle());
		int calls = 0;
		fixture.Client.Setup(client => client.GetObjectAsync("bucket", "segment.bulk", It.IsAny<CancellationToken>()))
			.ReturnsAsync(() =>
			{
				calls++;
				if (calls == 1)
				{
					if (!partialStream)
					{
						throw DataStoreS3RetryTests.Throttle();
					}
					return new GetObjectResponse { ResponseStream = failed, ContentLength = 3 };
				}
				return new GetObjectResponse { ResponseStream = new MemoryStream(new byte[] { 1, 2, 3 }), ContentLength = 3, LastModified = DateTime.UtcNow };
			});
		Task<bool> download = fixture.Store.GetFileAsync(new KeyspaceId("pool"), "segment.bulk", fixture.Destination, default);
		await fixture.Clock.BackoffScheduled.Task.WaitAsync(TimeSpan.FromSeconds(10));
		Assert.AreEqual(partialStream, failed.Disposed);
		Assert.HasCount(0, Directory.GetFiles(fixture.Root, "*.downloading"));
		CollectionAssert.AreEqual(new byte[] { 9 }, await File.ReadAllBytesAsync(fixture.Destination.FullName));
		fixture.Clock.Advance(TimeSpan.FromSeconds(5));
		Assert.IsTrue(await download.WaitAsync(TimeSpan.FromSeconds(10)));
		Assert.AreEqual(2, calls);
		CollectionAssert.AreEqual(new byte[] { 1, 2, 3 }, await File.ReadAllBytesAsync(fixture.Destination.FullName));
		Assert.HasCount(0, Directory.GetFiles(fixture.Root, "*.downloading"));
	}

	[TestMethod]
	public async Task StreamIoFailureIsNotRetriedAndPreservesDestinationAsync()
	{
		using DownloadFixture fixture = new();
		await File.WriteAllBytesAsync(fixture.Destination.FullName, new byte[] { 9 });
		using FailedDownloadStream failed = new(new IOException("Read failed"));
		using GetObjectResponse response = new() { ResponseStream = failed, ContentLength = 3 };
		fixture.Client.Setup(client => client.GetObjectAsync("bucket", "segment.bulk", It.IsAny<CancellationToken>()))
			.ReturnsAsync(response);
		await Assert.ThrowsExactlyAsync<IOException>(() => fixture.Store.GetFileAsync(new KeyspaceId("pool"), "segment.bulk", fixture.Destination, default));
		Assert.IsTrue(failed.Disposed);
		fixture.Client.Verify(client => client.GetObjectAsync("bucket", "segment.bulk", It.IsAny<CancellationToken>()), Times.Once);
		CollectionAssert.AreEqual(new byte[] { 9 }, await File.ReadAllBytesAsync(fixture.Destination.FullName));
		Assert.HasCount(0, Directory.GetFiles(fixture.Root, "*.downloading"));
	}

	[TestMethod]
	public async Task CancellationDuringCopyCleansPartialFileAsync()
	{
		using DownloadFixture fixture = new();
		await File.WriteAllBytesAsync(fixture.Destination.FullName, new byte[] { 9 });
		using FailedDownloadStream failed = new(null);
		using GetObjectResponse response = new() { ResponseStream = failed, ContentLength = 3 };
		fixture.Client.Setup(client => client.GetObjectAsync("bucket", "segment.bulk", It.IsAny<CancellationToken>()))
			.ReturnsAsync(response);
		using CancellationTokenSource cancellation = new();
		Task<bool> download = fixture.Store.GetFileAsync(new KeyspaceId("pool"), "segment.bulk", fixture.Destination, cancellation.Token);
		await failed.Reading.Task.WaitAsync(TimeSpan.FromSeconds(10));
		await cancellation.CancelAsync();
		await Assert.ThrowsAsync<OperationCanceledException>(() => download.WaitAsync(TimeSpan.FromSeconds(10)));
		Assert.IsTrue(failed.Disposed);
		fixture.Client.Verify(client => client.GetObjectAsync("bucket", "segment.bulk", It.IsAny<CancellationToken>()), Times.Once);
		CollectionAssert.AreEqual(new byte[] { 9 }, await File.ReadAllBytesAsync(fixture.Destination.FullName));
		Assert.HasCount(0, Directory.GetFiles(fixture.Root, "*.downloading"));
	}

	[TestMethod]
	public async Task ResponseDisposalFailureStopsRetriesAndCleansPartialDownloadAsync()
	{
		using DownloadFixture fixture = new();
		await File.WriteAllBytesAsync(fixture.Destination.FullName, new byte[] { 9 });
		using FailedDownloadStream failed = new(DataStoreS3RetryTests.Throttle()) { FailOnDispose = true };
		using GetObjectResponse response = new() { ResponseStream = failed, ContentLength = 3 };
		fixture.Client.Setup(client => client.GetObjectAsync("bucket", "segment.bulk", It.IsAny<CancellationToken>()))
			.ReturnsAsync(response);
		await Assert.ThrowsExactlyAsync<IOException>(() => fixture.Store.GetFileAsync(new KeyspaceId("pool"), "segment.bulk", fixture.Destination, default));
		fixture.Client.Verify(client => client.GetObjectAsync("bucket", "segment.bulk", It.IsAny<CancellationToken>()), Times.Once);
		CollectionAssert.AreEqual(new byte[] { 9 }, await File.ReadAllBytesAsync(fixture.Destination.FullName));
		Assert.HasCount(0, Directory.GetFiles(fixture.Root, "*.downloading"));
	}

	[TestMethod]
	public async Task HealthyDownloadCanTakeLongerThanOneMinuteAsync()
	{
		using DownloadFixture fixture = new();
		using ObservedDownloadStream stream = new(onRead: () => fixture.Clock.Advance(TimeSpan.FromSeconds(31)));
		using GetObjectResponse response = new() { ResponseStream = stream, ContentLength = 3, LastModified = DateTime.UtcNow };
		fixture.Client.Setup(client => client.GetObjectAsync("bucket", "segment.bulk", It.IsAny<CancellationToken>())).ReturnsAsync(response);

		Assert.IsTrue(await fixture.DownloadAsync().WaitAsync(TimeSpan.FromSeconds(10)));
		Assert.IsTrue(fixture.Clock.GetElapsedTime(0) > TimeSpan.FromMinutes(1));
		CollectionAssert.AreEqual(new byte[] { 1, 2, 3 }, await File.ReadAllBytesAsync(fixture.Destination.FullName));
		Assert.HasCount(0, Directory.GetFiles(fixture.Root, "*.downloading"));
	}

	[TestMethod]
	public async Task CancellationAfterPublicationStillReportsSuccessAsync()
	{
		using DownloadFixture fixture = new();
		using CancellationTokenSource cancellation = new();
		using ObservedDownloadStream stream = new(onDispose: () =>
		{
			Assert.IsTrue(File.Exists(fixture.Destination.FullName));
			cancellation.Cancel();
		});
		using GetObjectResponse response = new() { ResponseStream = stream, ContentLength = 3, LastModified = DateTime.UtcNow };
		fixture.Client.Setup(client => client.GetObjectAsync("bucket", "segment.bulk", It.IsAny<CancellationToken>())).ReturnsAsync(response);

		Assert.IsTrue(await fixture.DownloadAsync(cancellation.Token).WaitAsync(TimeSpan.FromSeconds(10)));
		Assert.IsTrue(cancellation.IsCancellationRequested);
		CollectionAssert.AreEqual(new byte[] { 1, 2, 3 }, await File.ReadAllBytesAsync(fixture.Destination.FullName));
		Assert.HasCount(0, Directory.GetFiles(fixture.Root, "*.downloading"));
	}

	private sealed class ObservedDownloadStream(Action? onRead = null, Action? onDispose = null) : MemoryStream(new byte[] { 1, 2, 3 })
	{
		private bool _disposed;

		public override ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default)
		{
			onRead?.Invoke();
			cancellationToken.ThrowIfCancellationRequested();
			return ValueTask.FromResult(base.Read(buffer.Span[..Math.Min(1, buffer.Length)]));
		}

		public override Task<int> ReadAsync(byte[] buffer, int offset, int count, CancellationToken cancellationToken) => ReadAsync(buffer.AsMemory(offset, count), cancellationToken).AsTask();

		protected override void Dispose(bool disposing)
		{
			if (!_disposed)
			{
				_disposed = true;
				onDispose?.Invoke();
			}
			base.Dispose(disposing);
		}
	}

	private sealed class FailedDownloadStream : MemoryStream
	{
		private readonly Exception? _failure;
		private bool _read;
		public bool Disposed { get; private set; }
		public bool FailOnDispose { get; set; }
		public TaskCompletionSource Reading { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);

		public FailedDownloadStream(Exception? failure) => _failure = failure;

		public override async ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default)
		{
			if (!_read)
			{
				_read = true;
				buffer.Span[0] = 7;
				return 1;
			}
			Reading.TrySetResult();
			if (_failure != null)
			{
				throw _failure;
			}
			await Task.Delay(Timeout.InfiniteTimeSpan, cancellationToken).WaitAsync(TimeSpan.FromSeconds(10), CancellationToken.None);
			return 0;
		}

		public override Task<int> ReadAsync(byte[] buffer, int offset, int count, CancellationToken cancellationToken) => ReadAsync(buffer.AsMemory(offset, count), cancellationToken).AsTask();

		protected override void Dispose(bool disposing)
		{
			bool fail = FailOnDispose && !Disposed;
			Disposed = true;
			base.Dispose(disposing);
			if (fail)
			{
				throw new IOException("Response disposal failed");
			}
		}
	}

	internal sealed class DownloadFixture : IDisposable
	{
		private readonly string _root = Directory.CreateTempSubdirectory("s3-datastore-tests-").FullName;
		public Mock<IAmazonS3> Client { get; } = new(MockBehavior.Strict);
		public S3RetryTestClock Clock { get; } = new();
		public string Root => _root;
		public AmazonS3Store Store { get; }
		public FileInfo Destination { get; }

		public DownloadFixture()
		{
			S3Settings settings = new()
			{
				SiteBucketsPerStoragePool = new Dictionary<string, Dictionary<string, string>>
				{
					["pool"] = new() { ["site"] = "bucket" }
				}
			};
			IOptionsMonitor<S3Settings> options = Mock.Of<IOptionsMonitor<S3Settings>>(monitor => monitor.CurrentValue == settings);
			JupiterSettings jupiter = new() { CurrentSite = "site" };
			Tracer tracer = TracerProvider.Default.GetTracer(nameof(S3DataStoreDownloadTests));
			BufferedPayloadOptions payloadOptions = new() { FilesystemTempPayloadRoot = _root };
			BufferedPayloadFactory payloadFactory = new(Mock.Of<IOptionsMonitor<BufferedPayloadOptions>>(monitor => monitor.CurrentValue == payloadOptions), tracer, NullLogger<BufferedPayloadFactory>.Instance);
			S3StorageBackendFactory backendFactory = new(Client.Object, options, tracer, NullLogger<AmazonStorageBackend>.Instance, payloadFactory);
			Store = new AmazonS3Store(Client.Object, options, Mock.Of<IOptionsMonitor<JupiterSettings>>(monitor => monitor.CurrentValue == jupiter),
				Mock.Of<INamespacePolicyResolver>(), NullLogger<AmazonS3Store>.Instance, backendFactory, Mock.Of<IServiceProvider>(), Clock);
			Destination = new FileInfo(Path.Combine(_root, "segment.bulk"));
		}

		public Task<bool> DownloadAsync(CancellationToken cancellationToken = default) => Store.GetFileAsync(new KeyspaceId("pool"), "segment.bulk", Destination, cancellationToken);

		public void FailWith(Exception exception)
		{
			Client.Setup(client => client.GetObjectAsync("bucket", "segment.bulk", It.IsAny<CancellationToken>())).ThrowsAsync(exception);
		}

		public void Dispose() => Directory.Delete(_root, recursive: true);
	}
}
