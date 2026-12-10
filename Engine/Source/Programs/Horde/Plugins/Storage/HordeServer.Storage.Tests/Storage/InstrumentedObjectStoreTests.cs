// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics.Metrics;
using EpicGames.Core;
using EpicGames.Horde.Storage;
using EpicGames.Horde.Storage.ObjectStores;
using HordeServer.Storage.ObjectStores;

namespace HordeServer.Tests.Storage;

[TestClass]
public sealed class InstrumentedObjectStoreTests : IDisposable
{
	readonly Meter _meter = new Meter("InstrumentedObjectStoreTests");
	readonly MetricRecorder _recorder;
	readonly ObjectStoreMetrics _metrics;

	public InstrumentedObjectStoreTests()
	{
		_recorder = new MetricRecorder(_meter, "horde.storage.object.");
		_metrics = new ObjectStoreMetrics(_meter);
	}

	public void Dispose()
	{
		_recorder.Dispose();
		_meter.Dispose();
	}

	sealed class FailingObjectStore : IObjectStore, IDisposable
	{
		public bool Disposed { get; private set; }
		public void Dispose() => Disposed = true;

		public bool SupportsRedirects => false;
		public Task<Stream> OpenAsync(ObjectKey key, int offset, int? length, CancellationToken cancellationToken = default) => throw new StorageException("Open failed");
		public Task<IReadOnlyMemoryOwner<byte>> ReadAsync(ObjectKey key, int offset, int? length, CancellationToken cancellationToken = default) => throw new StorageException("Read failed");
		public Task<bool> ExistsAsync(ObjectKey key, CancellationToken cancellationToken = default) => throw new OperationCanceledException(cancellationToken);

		// Like an HTTP request timing out: a cancellation exception which the caller did not ask for
		public Task<long> GetSizeAsync(ObjectKey key, CancellationToken cancellationToken = default) => throw new TaskCanceledException("The request was canceled due to the configured HttpClient.Timeout");

		// Fails part way through the upload
		public async Task WriteAsync(ObjectKey key, Stream stream, CancellationToken cancellationToken = default)
		{
			await stream.ReadExactlyAsync(new byte[10], cancellationToken);
			throw new StorageException("Write failed");
		}

		// Like the Azure store, which wraps every exception in its own type, including the caller cancelling
		public Task DeleteAsync(ObjectKey key, CancellationToken cancellationToken = default) => throw new StorageException("Delete failed", new OperationCanceledException(cancellationToken));

		public ValueTask<Uri?> TryGetReadRedirectAsync(ObjectKey key, CancellationToken cancellationToken = default) => default;
		public ValueTask<Uri?> TryGetWriteRedirectAsync(ObjectKey key, CancellationToken cancellationToken = default) => default;
		public void GetStats(StorageStats stats) { }
	}

	[TestMethod]
	public async Task RecordsSuccessfulOperationsAndBytesAsync()
	{
		using InstrumentedObjectStore store = new InstrumentedObjectStore(new MemoryObjectStore(), _metrics, "aws");
		ObjectKey key = new ObjectKey("test/object");

		await store.WriteAsync(key, new byte[] { 1, 2, 3, 4, 5 });
		Assert.IsTrue(await store.ExistsAsync(key));
		using (IReadOnlyMemoryOwner<byte> data = await store.ReadAsync(key))
		{
			Assert.AreEqual(5, data.Memory.Length);
		}
		await store.DeleteAsync(key);

		IReadOnlyList<RecordedMeasurement> durations = _recorder.Get("horde.storage.object.duration");
		CollectionAssert.AreEqual(new[] { "write", "exists", "read", "delete" }, durations.Select(x => x.GetTag("operation")).ToArray());
		Assert.IsTrue(durations.All(x => x.GetTag("backend") == "aws" && x.GetTag("outcome") == "success"));

		IReadOnlyList<RecordedMeasurement> bytes = _recorder.Get("horde.storage.object.bytes");
		Assert.AreEqual(5.0, bytes.Single(x => x.GetTag("direction") == "write").Value);
		Assert.AreEqual(5.0, bytes.Single(x => x.GetTag("direction") == "read").Value);
		Assert.AreEqual(0, _recorder.Get("horde.storage.object.errors").Count);
	}

	// A seekable stream can be positioned past its end; the byte counter must not go negative
	[TestMethod]
	public async Task CountsNoBytesForSeekableStreamPositionedPastItsEndAsync()
	{
		using InstrumentedObjectStore store = new InstrumentedObjectStore(new MemoryObjectStore(), _metrics, "aws");
		using MemoryStream stream = new MemoryStream(new byte[10]);
		stream.Position = 20;

		await store.WriteAsync(new ObjectKey("test/object"), stream);

		Assert.AreEqual(0.0, _recorder.Get("horde.storage.object.bytes").Single(x => x.GetTag("direction") == "write").Value);
	}

	sealed class NonSeekableStream(Stream inner) : Stream
	{
		public override bool CanRead => true;
		public override bool CanSeek => false;
		public override bool CanWrite => false;
		public override long Length => throw new NotSupportedException();
		public override long Position { get => throw new NotSupportedException(); set => throw new NotSupportedException(); }
		public override void Flush() { }
		public override int Read(byte[] buffer, int offset, int count) => inner.Read(buffer, offset, count);
		public override long Seek(long offset, SeekOrigin origin) => throw new NotSupportedException();
		public override void SetLength(long value) => throw new NotSupportedException();
		public override void Write(byte[] buffer, int offset, int count) => throw new NotSupportedException();
	}

	[TestMethod]
	public async Task CountsStreamedReadsAndNonSeekableWritesAsync()
	{
		using InstrumentedObjectStore store = new InstrumentedObjectStore(new MemoryObjectStore(), _metrics, "filesystem");
		ObjectKey key = new ObjectKey("test/streamed");

		using NonSeekableStream input = new NonSeekableStream(new MemoryStream(new byte[100]));
		await store.WriteAsync(key, input);

		await using (Stream stream = await store.OpenAsync(key, 0, null))
		{
			byte[] buffer = new byte[30];
			Assert.AreEqual(30, await stream.ReadAsync(buffer));
		}

		IReadOnlyList<RecordedMeasurement> bytes = _recorder.Get("horde.storage.object.bytes");
		Assert.AreEqual(100.0, bytes.Single(x => x.GetTag("direction") == "write").Value);
		Assert.AreEqual(30.0, bytes.Single(x => x.GetTag("direction") == "read").Value);
		Assert.AreEqual("success", _recorder.Get("horde.storage.object.duration").Single(x => x.GetTag("operation") == "stream_read").GetTag("outcome"));
	}

	/// <summary>
	/// Object store whose streams return some data, then throw the given exception
	/// </summary>
	sealed class InterruptedObjectStore(int bytesBeforeFailure, Exception exception) : IObjectStore
	{
		sealed class InterruptedStream(int bytesBeforeFailure, Exception exception) : Stream
		{
			int _remaining = bytesBeforeFailure;

			public override bool CanRead => true;
			public override bool CanSeek => false;
			public override bool CanWrite => false;
			public override long Length => throw new NotSupportedException();
			public override long Position { get => throw new NotSupportedException(); set => throw new NotSupportedException(); }
			public override void Flush() { }
			public override long Seek(long offset, SeekOrigin origin) => throw new NotSupportedException();
			public override void SetLength(long value) => throw new NotSupportedException();
			public override void Write(byte[] buffer, int offset, int count) => throw new NotSupportedException();

			public override int Read(byte[] buffer, int offset, int count) => Read(buffer.AsSpan(offset, count));
			public override ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default) => new ValueTask<int>(Read(buffer.Span));

			public override int Read(Span<byte> buffer)
			{
				if (_remaining == 0)
				{
					throw exception;
				}
				int read = Math.Min(buffer.Length, _remaining);
				_remaining -= read;
				return read;
			}
		}

		public bool SupportsRedirects => false;
		public Task<Stream> OpenAsync(ObjectKey key, int offset, int? length, CancellationToken cancellationToken = default) => Task.FromResult<Stream>(new InterruptedStream(bytesBeforeFailure, exception));
		public Task<IReadOnlyMemoryOwner<byte>> ReadAsync(ObjectKey key, int offset, int? length, CancellationToken cancellationToken = default) => throw new NotSupportedException();
		public Task WriteAsync(ObjectKey key, Stream stream, CancellationToken cancellationToken = default) => throw new NotSupportedException();
		public Task<bool> ExistsAsync(ObjectKey key, CancellationToken cancellationToken = default) => throw new NotSupportedException();
		public Task<long> GetSizeAsync(ObjectKey key, CancellationToken cancellationToken = default) => throw new NotSupportedException();
		public Task DeleteAsync(ObjectKey key, CancellationToken cancellationToken = default) => throw new NotSupportedException();
		public ValueTask<Uri?> TryGetReadRedirectAsync(ObjectKey key, CancellationToken cancellationToken = default) => default;
		public ValueTask<Uri?> TryGetWriteRedirectAsync(ObjectKey key, CancellationToken cancellationToken = default) => default;
		public void GetStats(StorageStats stats) { }
	}

	// The backend returns a stream successfully, but reading it fails part way: the open succeeded, the streamed read did not.
	// A read only counts as cancelled when the caller cancelled it, whatever the exception; a cancellation exception the caller did
	// not ask for is a timeout. Cancelled reads are not errors, and the bytes of a failed read are not counted.
	[TestMethod]
	[DataRow(false, true, "cancelled", null, DisplayName = "Read is cancelled and throws another exception")]
	[DataRow(true, false, "failure", "timeout", DisplayName = "Read times out")]
	public async Task RecordsStreamedReadInterruptedAfterPartialDataAsync(bool throwCancellation, bool callerCancels, string expectedOutcome, string? expectedErrorType)
	{
		using CancellationTokenSource cancellationSource = new CancellationTokenSource();
		Exception exception = throwCancellation ? new TaskCanceledException() : new IOException("Connection reset");
		using InstrumentedObjectStore store = new InstrumentedObjectStore(new InterruptedObjectStore(40, exception), _metrics, "aws");

		await using (Stream stream = await store.OpenAsync(new ObjectKey("test/object"), 0, null))
		{
			byte[] buffer = new byte[100];
			Assert.AreEqual(40, await stream.ReadAsync(buffer));
			if (callerCancels)
			{
				await cancellationSource.CancelAsync();
			}
			Exception thrown = await Assert.ThrowsAsync<Exception>(async () => await stream.ReadExactlyAsync(buffer, cancellationSource.Token));
			Assert.AreSame(exception, thrown);
		}

		IReadOnlyList<RecordedMeasurement> durations = _recorder.Get("horde.storage.object.duration");
		Assert.AreEqual("success", durations.Single(x => x.GetTag("operation") == "open").GetTag("outcome"));
		Assert.AreEqual(expectedOutcome, durations.Single(x => x.GetTag("operation") == "stream_read").GetTag("outcome"));
		Assert.AreEqual(0, _recorder.Get("horde.storage.object.bytes").Count);

		RecordedMeasurement? error = _recorder.Get("horde.storage.object.errors").SingleOrDefault();
		Assert.AreEqual(expectedErrorType, error?.GetTag("error_type"));
		Assert.IsTrue(error == null || error.GetTag("operation") == "stream_read");
	}

	// Only the caller cancelling counts as cancelled, even when the store wraps the cancellation in another exception. A request
	// timing out is a failure, with the timeout error type; other failures are tagged with the type of the exception thrown.
	[TestMethod]
	public async Task RecordsFailuresAndCancellationsAsync()
	{
		using FailingObjectStore inner = new FailingObjectStore();
		using InstrumentedObjectStore store = new InstrumentedObjectStore(inner, _metrics, "gcs");
		ObjectKey key = new ObjectKey("test/object");
		using CancellationTokenSource cancellationSource = new CancellationTokenSource();
		await cancellationSource.CancelAsync();

		await Assert.ThrowsExactlyAsync<StorageException>(() => store.ReadAsync(key, 0, null));
		await Assert.ThrowsExactlyAsync<OperationCanceledException>(() => store.ExistsAsync(key, cancellationSource.Token));
		await Assert.ThrowsExactlyAsync<TaskCanceledException>(() => store.GetSizeAsync(key));
		await Assert.ThrowsExactlyAsync<StorageException>(() => store.DeleteAsync(key, cancellationSource.Token));

		IReadOnlyList<RecordedMeasurement> durations = _recorder.Get("horde.storage.object.duration");
		Assert.AreEqual("failure", durations.Single(x => x.GetTag("operation") == "read").GetTag("outcome"));
		Assert.AreEqual("cancelled", durations.Single(x => x.GetTag("operation") == "exists").GetTag("outcome"));
		Assert.AreEqual("failure", durations.Single(x => x.GetTag("operation") == "get_size").GetTag("outcome"));
		Assert.AreEqual("cancelled", durations.Single(x => x.GetTag("operation") == "delete").GetTag("outcome"));

		IReadOnlyList<RecordedMeasurement> errors = _recorder.Get("horde.storage.object.errors");
		CollectionAssert.AreEqual(new[] { "read:StorageException", "get_size:timeout" }, errors.Select(x => $"{x.GetTag("operation")}:{x.GetTag("error_type")}").ToArray());
		Assert.IsTrue(errors.All(x => x.GetTag("backend") == "gcs" && x.Value == 1.0));
	}

	// The backend reads part of the stream before failing. A seekable write cannot tell how much was sent, so neither kind of
	// stream counts the bytes of a failed write.
	[TestMethod]
	[DataRow(true, DisplayName = "Seekable stream")]
	[DataRow(false, DisplayName = "Non-seekable stream")]
	public async Task CountsNoBytesForFailedWriteAsync(bool seekable)
	{
		using FailingObjectStore inner = new FailingObjectStore();
		using InstrumentedObjectStore store = new InstrumentedObjectStore(inner, _metrics, "aws");
		using MemoryStream data = new MemoryStream(new byte[100]);
		using Stream stream = seekable ? data : new NonSeekableStream(data);

		await Assert.ThrowsExactlyAsync<StorageException>(() => store.WriteAsync(new ObjectKey("test/object"), stream));

		Assert.AreEqual("failure", _recorder.Get("horde.storage.object.duration").Single(x => x.GetTag("operation") == "write").GetTag("outcome"));
		Assert.AreEqual("StorageException", _recorder.Get("horde.storage.object.errors").Single(x => x.GetTag("operation") == "write").GetTag("error_type"));
		Assert.AreEqual(0, _recorder.Get("horde.storage.object.bytes").Count);
	}

	/// <summary>
	/// Object store which can only delete keys in batches, like S3
	/// </summary>
	sealed class BatchDeleteObjectStore : IObjectStore
	{
		public List<IReadOnlyList<ObjectKey>> Batches { get; } = new List<IReadOnlyList<ObjectKey>>();
		public HashSet<ObjectKey> KeysToFail { get; } = new HashSet<ObjectKey>();

		public Task<IReadOnlyList<ObjectKey>> DeleteManyAsync(IReadOnlyList<ObjectKey> keys, CancellationToken cancellationToken = default)
		{
			Batches.Add(keys);
			return Task.FromResult<IReadOnlyList<ObjectKey>>(keys.Where(KeysToFail.Contains).ToList());
		}

		public bool SupportsRedirects => false;
		public Task<Stream> OpenAsync(ObjectKey key, int offset, int? length, CancellationToken cancellationToken = default) => throw new NotSupportedException();
		public Task<IReadOnlyMemoryOwner<byte>> ReadAsync(ObjectKey key, int offset, int? length, CancellationToken cancellationToken = default) => throw new NotSupportedException();
		public Task WriteAsync(ObjectKey key, Stream stream, CancellationToken cancellationToken = default) => throw new NotSupportedException();
		public Task<bool> ExistsAsync(ObjectKey key, CancellationToken cancellationToken = default) => throw new NotSupportedException();
		public Task<long> GetSizeAsync(ObjectKey key, CancellationToken cancellationToken = default) => throw new NotSupportedException();
		public Task DeleteAsync(ObjectKey key, CancellationToken cancellationToken = default) => throw new NotSupportedException();
		public ValueTask<Uri?> TryGetReadRedirectAsync(ObjectKey key, CancellationToken cancellationToken = default) => default;
		public ValueTask<Uri?> TryGetWriteRedirectAsync(ObjectKey key, CancellationToken cancellationToken = default) => default;
		public void GetStats(StorageStats stats) { }
	}

	// The interface default deletes keys one at a time, so the wrapper must forward DeleteManyAsync to keep S3 batching
	[TestMethod]
	public async Task ForwardsDeleteManyToInnerStoreAsync()
	{
		BatchDeleteObjectStore inner = new BatchDeleteObjectStore();
		using InstrumentedObjectStore store = new InstrumentedObjectStore(inner, _metrics, "aws");
		ObjectKey[] keys = [new ObjectKey("test/a"), new ObjectKey("test/b")];

		// Called through the interface, as the storage service does
		IObjectStore objectStore = store;
		await objectStore.DeleteManyAsync(keys);

		Assert.AreSame(keys, inner.Batches.Single());
	}

	// Keys which could not be deleted are returned rather than thrown, so the operation succeeds and they are counted separately
	[TestMethod]
	public async Task CountsKeysDeleteManyCouldNotDeleteAsync()
	{
		BatchDeleteObjectStore inner = new BatchDeleteObjectStore();
		inner.KeysToFail.Add(new ObjectKey("test/b"));
		inner.KeysToFail.Add(new ObjectKey("test/c"));
		using InstrumentedObjectStore store = new InstrumentedObjectStore(inner, _metrics, "aws");

		IReadOnlyList<ObjectKey> failedKeys = await store.DeleteManyAsync([new ObjectKey("test/a"), new ObjectKey("test/b"), new ObjectKey("test/c")]);

		Assert.AreEqual(2, failedKeys.Count);
		Assert.AreEqual("success", _recorder.Get("horde.storage.object.duration").Single(x => x.GetTag("operation") == "delete_many").GetTag("outcome"));
		RecordedMeasurement deleteFailures = _recorder.Get("horde.storage.object.delete_failures").Single();
		Assert.AreEqual(2.0, deleteFailures.Value);
		Assert.AreEqual("aws", deleteFailures.GetTag("backend"));
	}

	// Reporting the reads must not stop the inner stream being disposed: AWS streams hold a slot of the S3 concurrency limit until then
	[TestMethod]
	[DataRow(false, DisplayName = "Dispose")]
	[DataRow(true, DisplayName = "DisposeAsync")]
	public async Task DisposesInnerStreamWhenReportingReadsFailsAsync(bool disposeAsync)
	{
		using MemoryStream inner = new MemoryStream(new byte[10]);
		await using ByteCountingStream stream = new ByteCountingStream(inner, _ => throw new InvalidOperationException("Reporting failed"));

		if (disposeAsync)
		{
			await Assert.ThrowsExactlyAsync<InvalidOperationException>(async () => await stream.DisposeAsync());
		}
		else
		{
			Assert.ThrowsExactly<InvalidOperationException>(() => stream.Dispose());
		}

		// A disposed MemoryStream can no longer be read
		Assert.IsFalse(inner.CanRead);
	}

	[TestMethod]
	public void DisposingWrapperDisposesInnerStore()
	{
		using FailingObjectStore inner = new FailingObjectStore();
		new InstrumentedObjectStore(inner, _metrics, "gcs").Dispose();
		Assert.IsTrue(inner.Disposed);

		// Stores which are not disposable are left alone
		new InstrumentedObjectStore(new MemoryObjectStore(), _metrics, "filesystem").Dispose();
	}
}
