// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers;
using System.Collections.Concurrent;
using System.IO;
using System.Linq;
using System.Net;
using System.Threading;
using System.Threading.Tasks;
using Amazon.Runtime;
using Amazon.Runtime.Internal.Util;
using Amazon.S3;
using Amazon.S3.Model;
using Jupiter.Common.Implementation;
using Jupiter.Implementation;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry.Trace;

// These tests intentionally exercise synchronous reads and disposal alongside async APIs.
#pragma warning disable CA1849

namespace Jupiter.Tests.Unit;

[TestClass]
public class S3MultipartDownloadTests
{
	[TestMethod]
	[DataRow(14, false)]
	[DataRow(15, false)]
	[DataRow(16, true)]
	public async Task ThresholdAndRoundTripAsync(int threshold, bool inMemory)
	{
		using DownloadFixture fixture = new DownloadFixture(threshold);
		BlobContents contents = (await fixture.Backend.TryReadAsync("blob"))!;
		Stream stream = contents.Stream;
		Assert.AreEqual(15L, contents.Length);
		Assert.AreEqual(15L, stream.Length);
		Assert.IsTrue(stream.CanSeek);
		Assert.AreEqual(inMemory ? 3 : 0, fixture.Pool.Outstanding);
		Assert.AreEqual(inMemory, contents.BufferedPayload == null);
		Assert.IsTrue(fixture.Responses.All(response => response.Disposals == 1));

		byte[] bytes = new byte[15];
		await stream.ReadExactlyAsync(bytes);
		CollectionAssert.AreEqual(fixture.Expected, bytes);
		Assert.AreEqual(-1, stream.ReadByte());
		Assert.AreEqual(0, await stream.ReadAsync(bytes.AsMemory()));
		Assert.AreEqual(0L, stream.Seek(0, SeekOrigin.Begin));
		using MemoryStream destination = new MemoryStream();
		await stream.CopyToAsync(destination);
		CollectionAssert.AreEqual(fixture.Expected, destination.ToArray());

		await contents.DisposeAsync();
		contents.Dispose();
		Assert.AreEqual(0, fixture.Pool.Outstanding);
		Assert.AreEqual(3, fixture.Pool.Returns);
		Assert.AreEqual(0, Directory.GetFiles(fixture.TempDirectory).Length);
		Assert.ThrowsExactly<ObjectDisposedException>(() => contents.Stream.ReadByte());
	}

	[TestMethod]
	public async Task SeekAndReadAcrossPartBoundariesAsync()
	{
		using DownloadFixture fixture = new DownloadFixture();
		await using BlobContents contents = (await fixture.Backend.TryReadAsync("blob"))!;
		Stream stream = contents.Stream;
		stream.Position = 5;
		byte[] bytes = new byte[8];
		Assert.AreEqual(8, stream.Read(bytes, 0, bytes.Length));
		CollectionAssert.AreEqual(fixture.Expected[5..13], bytes);
		Assert.AreEqual(13L, stream.Position);
		Assert.AreEqual(11L, stream.Seek(-2, SeekOrigin.Current));
		Assert.AreEqual(12, stream.ReadByte());
		Assert.AreEqual(14L, stream.Seek(-1, SeekOrigin.End));
		Assert.AreEqual(15, stream.ReadByte());
		Assert.AreEqual(18L, stream.Seek(3, SeekOrigin.End));
		Assert.AreEqual(-1, stream.ReadByte());
		Assert.AreEqual(18L, stream.Position);
		Assert.ThrowsExactly<IOException>(() => stream.Seek(-1, SeekOrigin.Begin));
		Assert.ThrowsExactly<ArgumentOutOfRangeException>(() => stream.Position = -1);
		stream.Position = 0;
		Assert.AreEqual(0, stream.Read(Span<byte>.Empty));
		Assert.AreEqual(1, stream.ReadByte());
		Assert.ThrowsExactly<ArgumentNullException>(() => stream.Read(null!, 0, 0));
		Assert.ThrowsExactly<ArgumentOutOfRangeException>(() => stream.Read(bytes, -1, 1));
	}

	[TestMethod]
	[DataRow(false, false)]
	[DataRow(false, true)]
	[DataRow(true, false)]
	[DataRow(true, true)]
	public async Task DisposingUnreadOrPartialDownloadReturnsRentalsOnceAsync(bool read, bool asynchronously)
	{
		using DownloadFixture fixture = new DownloadFixture();
		BlobContents contents = (await fixture.Backend.TryReadAsync("blob"))!;
		Stream stream = contents.Stream;
		if (read)
		{
			Assert.AreEqual(1, stream.ReadByte());
		}
		if (asynchronously)
		{
			await stream.DisposeAsync();
		}
		else
		{
			stream.Close();
		}
		contents.Dispose();
		await contents.DisposeAsync();
		Assert.AreEqual(0, fixture.Pool.Outstanding);
		Assert.AreEqual(3, fixture.Pool.Returns);
		Assert.IsFalse(stream.CanRead);
		Assert.IsFalse(stream.CanSeek);
		Assert.ThrowsExactly<ObjectDisposedException>(() => stream.ReadByte());
		Assert.ThrowsExactly<ObjectDisposedException>(() => stream.Seek(0, SeekOrigin.Begin));
	}

	[TestMethod]
	[DataRow(1)]
	[DataRow(3)]
	public async Task TruncatedPartReleasesEveryRentalAsync(int truncatedPart)
	{
		using DownloadFixture fixture = new DownloadFixture();
		fixture.ResponseFactory = (part, _) => Task.FromResult(fixture.CreateResponse(part, truncate: part == truncatedPart));
		await Assert.ThrowsExactlyAsync<EndOfStreamException>(() => fixture.Backend.TryReadAsync("blob"));
		Assert.AreEqual(0, fixture.Pool.Outstanding);
		Assert.IsTrue(fixture.Responses.All(response => response.Disposals == 1));
	}

	[TestMethod]
	[DataRow(1)]
	[DataRow(3)]
	public async Task SdkChecksumFailureReleasesEveryRentalAsync(int corruptPart)
	{
		using DownloadFixture fixture = new DownloadFixture();
		fixture.ResponseFactory = (part, _) =>
		{
			GetObjectResponse response = fixture.CreateResponse(part);
			if (part == corruptPart)
			{
				response.ResponseStream = new MD5Stream(response.ResponseStream, new byte[16], response.ContentLength);
			}
			return Task.FromResult(response);
		};
		await Assert.ThrowsAsync<AmazonClientException>(() => fixture.Backend.TryReadAsync("blob"));
		Assert.AreEqual(0, fixture.Pool.Outstanding);
	}

	[TestMethod]
	public async Task CancellationWaitsForInFlightReadBeforeReturningBuffersAsync()
	{
		using DownloadFixture fixture = new DownloadFixture();
		using CancellationTokenSource cancellation = new CancellationTokenSource();
		TaskCompletionSource entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		fixture.ResponseFactory = (part, token) =>
		{
			GetObjectResponse response = fixture.CreateResponse(part);
			if (part == 2)
			{
				response.ResponseStream.Dispose();
				response.ResponseStream = new GatedReadStream(entered, release, token);
			}
			return Task.FromResult(response);
		};
		Task<BlobContents?> download = fixture.Backend.TryReadAsync("blob", cancellationToken: cancellation.Token);
		await entered.Task.WaitAsync(TimeSpan.FromSeconds(10));
		cancellation.Cancel();
		Assert.IsFalse(download.IsCompleted);
		Assert.AreEqual(0, fixture.Pool.Returns);
		release.SetResult();
		await Assert.ThrowsAsync<OperationCanceledException>(() => download);
		Assert.AreEqual(0, fixture.Pool.Outstanding);
	}

	[TestMethod]
	public async Task ParallelFailureCancelsOtherRequestsAndCleansUpAsync()
	{
		using DownloadFixture fixture = new DownloadFixture();
		TaskCompletionSource entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		fixture.ResponseFactory = async (part, token) =>
		{
			if (part == 2)
			{
				// A single-worker runtime cannot start part 3 until this worker exits.
				if (Environment.ProcessorCount > 1)
				{
					await entered.Task.WaitAsync(TimeSpan.FromSeconds(10), token);
				}
				throw new IOException("S3 read failed");
			}
			if (part == 3)
			{
				entered.SetResult();
				await Task.Delay(Timeout.Infinite, token);
			}
			return fixture.CreateResponse(part);
		};
		await Assert.ThrowsAsync<IOException>(() => fixture.Backend.TryReadAsync("blob"));
		Assert.AreEqual(0, fixture.Pool.Outstanding);
		Assert.IsTrue(fixture.Responses.All(response => response.Disposals == 1));
	}

	[TestMethod]
	public async Task CancelledConsumerReadDoesNotAdvancePositionAsync()
	{
		using DownloadFixture fixture = new DownloadFixture();
		await using BlobContents contents = (await fixture.Backend.TryReadAsync("blob"))!;
		using CancellationTokenSource cancellation = new CancellationTokenSource();
		cancellation.Cancel();
		await Assert.ThrowsAsync<OperationCanceledException>(async () => { _ = await contents.Stream.ReadAsync(new byte[3], cancellation.Token); });
		Assert.AreEqual(0L, contents.Stream.Position);
	}

	[TestMethod]
	[DataRow(true)]
	[DataRow(false)]
	public async Task SinglePartStreamRemainsReadableUntilConsumerDisposesAsync(bool multipartEnabled)
	{
		using DownloadFixture fixture = new DownloadFixture();
		fixture.Settings.UseMultiPartDownload = multipartEnabled;
		fixture.ResponseFactory = (_, _) =>
		{
			GetObjectResponse response = fixture.CreateResponse(1);
			response.PartsCount = 1;
			return Task.FromResult(response);
		};
		BlobContents contents = (await fixture.Backend.TryReadAsync("blob"))!;
		Assert.AreEqual(0, fixture.Pool.Outstanding);
		Assert.AreEqual(0, fixture.Responses.Single().Disposals);
		Assert.AreEqual(1, contents.Stream.ReadByte());
		await contents.DisposeAsync();
		Assert.AreEqual(1, fixture.Responses.Single().Disposals);
	}

	[TestMethod]
	[DataRow("NoSuchKey")]
	[DataRow("NoSuchBucket")]
	public async Task MissingObjectPreservesNullResultAsync(string errorCode)
	{
		using DownloadFixture fixture = new DownloadFixture();
		fixture.ResponseFactory = (_, _) => throw new AmazonS3Exception("missing") { ErrorCode = errorCode, StatusCode = HttpStatusCode.NotFound };
		Assert.IsNull(await fixture.Backend.TryReadAsync("blob"));
		Assert.AreEqual(0, fixture.Pool.Outstanding);
	}

	[TestMethod]
	public async Task ThrottlingPreservesErrorMappingAsync()
	{
		using DownloadFixture fixture = new DownloadFixture();
		fixture.ResponseFactory = (_, _) => throw new AmazonS3Exception("throttled") { StatusCode = HttpStatusCode.TooManyRequests };
		await Assert.ThrowsExactlyAsync<ResourceHasToManyRequestsException>(() => fixture.Backend.TryReadAsync("blob"));
	}

	internal sealed class DownloadFixture : IDisposable
	{
		private readonly Mock<IAmazonS3> _client = new Mock<IAmazonS3>(MockBehavior.Strict);
		public string TempDirectory { get; } = Path.Combine(Path.GetTempPath(), "multipart-tests-" + Guid.NewGuid().ToString("N"));
		public TrackingPool Pool { get; } = new TrackingPool();
		public S3Settings Settings { get; } = new S3Settings();
		public ConcurrentBag<ShortReadStream> Responses { get; } = new ConcurrentBag<ShortReadStream>();
		public byte[] Expected { get; } = Enumerable.Range(1, 15).Select(value => (byte)value).ToArray();
		public Func<int, CancellationToken, Task<GetObjectResponse>> ResponseFactory { get; set; }
		public AmazonStorageBackend Backend { get; }
		public BufferedPayloadFactory PayloadFactory { get; }

		public DownloadFixture(int threshold = int.MaxValue)
		{
			Settings.MultiPartMaxMemoryBufferSize = threshold;
			ResponseFactory = (part, _) => Task.FromResult(CreateResponse(part));
			_client.Setup(client => client.GetObjectAsync(It.IsAny<GetObjectRequest>(), It.IsAny<CancellationToken>()))
				.Returns((GetObjectRequest request, CancellationToken token) => ResponseFactory(request.PartNumber ?? 1, token));
			_client.Setup(client => client.GetObjectAsync(It.IsAny<string>(), It.IsAny<string>(), It.IsAny<CancellationToken>()))
				.Returns((string _, string _, CancellationToken token) => ResponseFactory(1, token));
			Tracer tracer = TracerProvider.Default.GetTracer("MultipartTests");
			PayloadFactory = new BufferedPayloadFactory(Mock.Of<IOptionsMonitor<BufferedPayloadOptions>>(options => options.CurrentValue == new BufferedPayloadOptions { FilesystemTempPayloadRoot = TempDirectory }), tracer, NullLogger<BufferedPayloadFactory>.Instance);
			Backend = new AmazonStorageBackend(_client.Object, "bucket", Mock.Of<IOptionsMonitor<S3Settings>>(options => options.CurrentValue == Settings), tracer, NullLogger<AmazonStorageBackend>.Instance, PayloadFactory, Pool);
		}

		public GetObjectResponse CreateResponse(int part, bool truncate = false)
		{
			(int start, int length) = part switch { 1 => (0, 7), 2 => (7, 5), _ => (12, 3) };
			ShortReadStream stream = new ShortReadStream(Expected[start..(start + length - (truncate ? 1 : 0))]);
			Responses.Add(stream);
			return new GetObjectResponse { ContentLength = length, PartsCount = 3, ResponseStream = stream };
		}

		public void Dispose()
		{
			Directory.Delete(TempDirectory, recursive: true);
		}
	}

	internal sealed class TrackingPool : ArrayPool<byte>
	{
		private readonly ConcurrentDictionary<byte[], byte> _rentals = new ConcurrentDictionary<byte[], byte>();
		private int _returns;
		public int Outstanding => _rentals.Count;
		public int Returns => _returns;
		public override byte[] Rent(int minimumLength)
		{
			byte[] buffer = new byte[minimumLength + 17];
			Array.Fill(buffer, (byte)0xcc);
			Assert.IsTrue(_rentals.TryAdd(buffer, 0));
			return buffer;
		}
		public override void Return(byte[] array, bool clearArray = false)
		{
			Assert.IsTrue(_rentals.TryRemove(array, out _), "Rental returned more than once.");
			Array.Fill(array, (byte)0xdd);
			Interlocked.Increment(ref _returns);
		}
	}

	internal sealed class ShortReadStream(byte[] bytes) : MemoryStream(bytes)
	{
		public int Disposals { get; private set; }
		public override ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default)
		{
			return base.ReadAsync(buffer[..Math.Min(2, buffer.Length)], cancellationToken);
		}
		protected override void Dispose(bool disposing)
		{
			if (disposing)
			{
				Disposals++;
			}
			base.Dispose(disposing);
		}
	}

	private sealed class GatedReadStream(TaskCompletionSource entered, TaskCompletionSource release, CancellationToken token) : MemoryStream
	{
		public override async ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default)
		{
			entered.SetResult();
			await release.Task;
			token.ThrowIfCancellationRequested();
			throw new InvalidOperationException("Expected download cancellation.");
		}
	}
}
