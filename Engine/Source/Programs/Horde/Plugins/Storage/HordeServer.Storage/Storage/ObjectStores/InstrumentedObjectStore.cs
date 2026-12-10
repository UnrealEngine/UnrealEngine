// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Diagnostics.Metrics;
using EpicGames.Core;
using EpicGames.Horde.Storage;

namespace HordeServer.Storage.ObjectStores
{
	/// <summary>
	/// OpenTelemetry instruments shared by all <see cref="InstrumentedObjectStore"/> instances
	/// </summary>
	sealed class ObjectStoreMetrics
	{
		/// <summary>
		/// Duration of object store operations
		/// </summary>
		public Histogram<double> Duration { get; }

		/// <summary>
		/// Number of failed object store operations
		/// </summary>
		public Counter<long> Errors { get; }

		/// <summary>
		/// Bytes read from and written to object stores
		/// </summary>
		public Counter<long> Bytes { get; }

		/// <summary>
		/// Number of keys which a batch delete could not delete
		/// </summary>
		public Counter<long> DeleteFailures { get; }

		/// <summary>
		/// Constructor
		/// </summary>
		public ObjectStoreMetrics(Meter meter)
		{
			Duration = meter.CreateHistogram<double>("horde.storage.object.duration", unit: "s", description: "Duration of object store operations, by backend, operation and outcome (success, failure, cancelled). Includes time queued behind the backend's limit on concurrent requests (S3, GCS), so it is the latency seen by the server rather than the service's response time. The S3 and GCS stores retry failed writes themselves: a write which succeeds after retrying is one successful operation, and its duration includes the delays between attempts.");
			Errors = meter.CreateCounter<long>("horde.storage.object.errors", description: "Number of failed object store operations, by backend, operation and error type: timeout for a request which timed out, otherwise the type name of the exception thrown. Operations cancelled by the caller are not counted.");
			Bytes = meter.CreateCounter<long>("horde.storage.object.bytes", unit: "By", description: "Bytes read from and written to object stores by the server, by backend and direction. Only operations which succeed are counted. Transfers made by clients through redirect URLs are not included.");
			DeleteFailures = meter.CreateCounter<long>("horde.storage.object.delete_failures", description: "Number of keys which delete_many could not delete, by backend. These failures are returned rather than thrown, so the delete_many operation is still recorded as a success.");
		}
	}

	/// <summary>
	/// Object store which records the duration, outcome and size of operations on another object store. Bytes are only counted
	/// for operations which succeed, because a failed seekable write cannot tell how much of the stream was sent.
	/// Implements <see cref="IDisposable"/> so that disposing the wrapper still disposes stores which need it (eg. GCS).
	/// </summary>
	sealed class InstrumentedObjectStore : IObjectStore, IDisposable
	{
		readonly IObjectStore _inner;
		readonly ObjectStoreMetrics _metrics;
		readonly string _backend;

		/// <inheritdoc/>
		public bool SupportsRedirects => _inner.SupportsRedirects;

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="inner">Object store to instrument</param>
		/// <param name="metrics">Instruments to record to</param>
		/// <param name="backend">Name of the backend type, used to tag metrics</param>
		public InstrumentedObjectStore(IObjectStore inner, ObjectStoreMetrics metrics, string backend)
		{
			_inner = inner;
			_metrics = metrics;
			_backend = backend;
		}

		void RecordDuration(string operation, TimeSpan duration, string outcome)
		{
			TagList tags = new TagList
			{
				{ "backend", _backend },
				{ "operation", operation },
				{ "outcome", outcome }
			};
			_metrics.Duration.Record(duration.TotalSeconds, tags);
		}

		void RecordFailure(string operation, TimeSpan duration, string outcome, string errorType)
		{
			RecordDuration(operation, duration, outcome);
			if (outcome == "failure")
			{
				TagList tags = new TagList
				{
					{ "backend", _backend },
					{ "operation", operation },
					{ "error_type", errorType }
				};
				_metrics.Errors.Add(1, tags);
			}
		}

		void RecordBytes(string direction, long bytes)
		{
			_metrics.Bytes.Add(bytes, new KeyValuePair<string, object?>("backend", _backend), new KeyValuePair<string, object?>("direction", direction));
		}

		// Outcome of an operation which threw. Only the caller cancelling counts as cancelled, whatever the exception, because some
		// stores wrap the cancellation in their own exception type (eg. Azure). HTTP clients also throw TaskCanceledException when a
		// request times out, which is a failure of the backend.
		internal static string GetFailureOutcome(CancellationToken cancellationToken)
			=> cancellationToken.IsCancellationRequested ? "cancelled" : "failure";

		// Error type of a failed operation: a cancellation which the caller did not ask for is a timeout
		internal static string GetErrorType(Exception ex)
			=> (ex is OperationCanceledException) ? "timeout" : ex.GetType().Name;

		async Task<T> TimeAsync<T>(string operation, Func<Task<T>> func, CancellationToken cancellationToken)
		{
			long startTimestamp = Stopwatch.GetTimestamp();
			try
			{
				T result = await func();
				RecordDuration(operation, Stopwatch.GetElapsedTime(startTimestamp), "success");
				return result;
			}
			catch (Exception ex)
			{
				RecordFailure(operation, Stopwatch.GetElapsedTime(startTimestamp), GetFailureOutcome(cancellationToken), GetErrorType(ex));
				throw;
			}
		}

		/// <summary>
		/// Opens a stream to read an object. The <c>open</c> operation covers the time to obtain the stream. Reading the stream is
		/// recorded as a separate <c>stream_read</c> operation when it is disposed, with the time spent inside reads and whether any
		/// of them failed. GCS downloads the whole object when it is opened, so for GCS <c>open</c> covers the transfer and
		/// <c>stream_read</c> only measures copies from memory.
		/// </summary>
		public async Task<Stream> OpenAsync(ObjectKey key, int offset, int? length, CancellationToken cancellationToken = default)
		{
			Stream stream = await TimeAsync("open", () => _inner.OpenAsync(key, offset, length, cancellationToken), cancellationToken);
			return new ByteCountingStream(stream, OnStreamDisposed);
		}

		void OnStreamDisposed(ByteCountingStream stream)
		{
			if (stream.ReadAttempted)
			{
				string outcome = stream.ReadOutcome;
				if (outcome == "success")
				{
					RecordDuration("stream_read", stream.ReadDuration, outcome);
					RecordBytes("read", stream.BytesRead);
				}
				else
				{
					RecordFailure("stream_read", stream.ReadDuration, outcome, stream.ReadErrorType!);
				}
			}
		}

		/// <inheritdoc/>
		public async Task<IReadOnlyMemoryOwner<byte>> ReadAsync(ObjectKey key, int offset, int? length, CancellationToken cancellationToken = default)
		{
			IReadOnlyMemoryOwner<byte> result = await TimeAsync("read", () => _inner.ReadAsync(key, offset, length, cancellationToken), cancellationToken);
			RecordBytes("read", result.Memory.Length);
			return result;
		}

		/// <inheritdoc/>
		public async Task WriteAsync(ObjectKey key, Stream stream, CancellationToken cancellationToken = default)
		{
			if (stream.CanSeek)
			{
				// Backends may rewind and re-read seekable streams when retrying, so count the remaining length once.
				// A stream positioned past its end has nothing left to write.
				long length = Math.Max(0, stream.Length - stream.Position);
				await TimeAsync("write", async () =>
				{
					await _inner.WriteAsync(key, stream, cancellationToken);
					return true;
				}, cancellationToken);
				RecordBytes("write", length);
			}
			else
			{
				// Non-seekable streams can only be read once, so count the bytes the backend reads from them
				await using ByteCountingStream countingStream = new ByteCountingStream(stream, onDispose: null, leaveOpen: true);
				await TimeAsync("write", async () =>
				{
					await _inner.WriteAsync(key, countingStream, cancellationToken);
					return true;
				}, cancellationToken);
				RecordBytes("write", countingStream.BytesRead);
			}
		}

		/// <inheritdoc/>
		public Task<bool> ExistsAsync(ObjectKey key, CancellationToken cancellationToken = default)
			=> TimeAsync("exists", () => _inner.ExistsAsync(key, cancellationToken), cancellationToken);

		/// <inheritdoc/>
		public Task<long> GetSizeAsync(ObjectKey key, CancellationToken cancellationToken = default)
			=> TimeAsync("get_size", () => _inner.GetSizeAsync(key, cancellationToken), cancellationToken);

		/// <inheritdoc/>
		public Task DeleteAsync(ObjectKey key, CancellationToken cancellationToken = default)
			=> TimeAsync("delete", async () =>
			{
				await _inner.DeleteAsync(key, cancellationToken);
				return true;
			}, cancellationToken);

		/// <summary>
		/// Forwarded so that a batch implementation in the inner store is used (S3 deletes up to 1000 keys per request) rather than
		/// the interface default, which deletes keys one at a time. Keys which could not be deleted are returned rather than thrown,
		/// so they do not change the outcome, and are counted separately.
		/// </summary>
		public async Task<IReadOnlyList<ObjectKey>> DeleteManyAsync(IReadOnlyList<ObjectKey> keys, CancellationToken cancellationToken = default)
		{
			IReadOnlyList<ObjectKey> failedKeys = await TimeAsync("delete_many", () => _inner.DeleteManyAsync(keys, cancellationToken), cancellationToken);
			if (failedKeys.Count > 0)
			{
				_metrics.DeleteFailures.Add(failedKeys.Count, new KeyValuePair<string, object?>("backend", _backend));
			}
			return failedKeys;
		}

		/// <inheritdoc/>
		public ValueTask<Uri?> TryGetReadRedirectAsync(ObjectKey key, CancellationToken cancellationToken = default)
			=> _inner.TryGetReadRedirectAsync(key, cancellationToken);

		/// <inheritdoc/>
		public ValueTask<Uri?> TryGetWriteRedirectAsync(ObjectKey key, CancellationToken cancellationToken = default)
			=> _inner.TryGetWriteRedirectAsync(key, cancellationToken);

		/// <inheritdoc/>
		public void GetStats(StorageStats stats)
			=> _inner.GetStats(stats);

		/// <inheritdoc/>
		public void Dispose()
			=> (_inner as IDisposable)?.Dispose();
	}

	/// <summary>
	/// Read-through stream which counts the bytes read from another stream, the time spent reading it and whether any read failed
	/// </summary>
	sealed class ByteCountingStream : Stream
	{
		readonly Stream _inner;
		readonly Action<ByteCountingStream>? _onDispose;
		readonly bool _leaveOpen;
		long _bytesRead;
		long _readTicks;
		int _readAttempted;
		string? _failureOutcome;
		string? _failureErrorType;
		bool _disposed;

		/// <summary>
		/// Number of bytes read from the stream so far
		/// </summary>
		public long BytesRead => Interlocked.Read(ref _bytesRead);

		/// <summary>
		/// Whether any read was attempted on the stream
		/// </summary>
		public bool ReadAttempted => Volatile.Read(ref _readAttempted) != 0;

		/// <summary>
		/// Total time spent inside reads of the inner stream. Excludes the time the caller spends between reads.
		/// </summary>
		public TimeSpan ReadDuration => Stopwatch.GetElapsedTime(0, Interlocked.Read(ref _readTicks));

		/// <summary>
		/// Outcome of the reads: success, or the outcome of the first read which threw (failure, or cancelled if the caller cancelled it)
		/// </summary>
		public string ReadOutcome => Volatile.Read(ref _failureOutcome) ?? "success";

		/// <summary>
		/// Error type of the first read which threw, or null if none did
		/// </summary>
		public string? ReadErrorType => Volatile.Read(ref _failureErrorType);

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="inner">Stream to read from</param>
		/// <param name="onDispose">Callback invoked once when this stream is disposed, to report the reads made from it</param>
		/// <param name="leaveOpen">Whether to leave the inner stream open when this stream is disposed</param>
		public ByteCountingStream(Stream inner, Action<ByteCountingStream>? onDispose, bool leaveOpen = false)
		{
			_inner = inner;
			_onDispose = onDispose;
			_leaveOpen = leaveOpen;
		}

		long StartRead()
		{
			Volatile.Write(ref _readAttempted, 1);
			return Stopwatch.GetTimestamp();
		}

		int EndRead(long startTimestamp, int bytes)
		{
			Interlocked.Add(ref _readTicks, Stopwatch.GetTimestamp() - startTimestamp);
			Interlocked.Add(ref _bytesRead, bytes);
			return bytes;
		}

		// Synchronous reads have no cancellation token, so any exception they throw is a failure
		void FailRead(long startTimestamp, Exception ex, CancellationToken cancellationToken = default)
		{
			Interlocked.Add(ref _readTicks, Stopwatch.GetTimestamp() - startTimestamp);
			if (Interlocked.CompareExchange(ref _failureOutcome, InstrumentedObjectStore.GetFailureOutcome(cancellationToken), null) == null)
			{
				Volatile.Write(ref _failureErrorType, InstrumentedObjectStore.GetErrorType(ex));
			}
		}

		/// <inheritdoc/>
		public override bool CanRead => _inner.CanRead;

		/// <inheritdoc/>
		public override bool CanSeek => _inner.CanSeek;

		/// <inheritdoc/>
		public override bool CanWrite => false;

		/// <inheritdoc/>
		public override long Length => _inner.Length;

		/// <inheritdoc/>
		public override long Position
		{
			get => _inner.Position;
			set => _inner.Position = value;
		}

		/// <inheritdoc/>
		public override void Flush() => _inner.Flush();

		/// <inheritdoc/>
		public override int Read(byte[] buffer, int offset, int count)
		{
			long startTimestamp = StartRead();
			try
			{
				return EndRead(startTimestamp, _inner.Read(buffer, offset, count));
			}
			catch (Exception ex)
			{
				FailRead(startTimestamp, ex);
				throw;
			}
		}

		/// <inheritdoc/>
		public override int Read(Span<byte> buffer)
		{
			long startTimestamp = StartRead();
			try
			{
				return EndRead(startTimestamp, _inner.Read(buffer));
			}
			catch (Exception ex)
			{
				FailRead(startTimestamp, ex);
				throw;
			}
		}

		/// <inheritdoc/>
		public override Task<int> ReadAsync(byte[] buffer, int offset, int count, CancellationToken cancellationToken)
			=> ReadAsync(buffer.AsMemory(offset, count), cancellationToken).AsTask();

		/// <inheritdoc/>
		public override async ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default)
		{
			long startTimestamp = StartRead();
			try
			{
				return EndRead(startTimestamp, await _inner.ReadAsync(buffer, cancellationToken));
			}
			catch (Exception ex)
			{
				FailRead(startTimestamp, ex, cancellationToken);
				throw;
			}
		}

		/// <inheritdoc/>
		public override long Seek(long offset, SeekOrigin origin) => _inner.Seek(offset, origin);

		/// <inheritdoc/>
		public override void SetLength(long value) => throw new NotSupportedException();

		/// <inheritdoc/>
		public override void Write(byte[] buffer, int offset, int count) => throw new NotSupportedException();

		// Returns true the first time the stream is disposed
		bool MarkDisposed()
		{
			if (_disposed)
			{
				return false;
			}
			_disposed = true;
			return true;
		}

		// The reads are reported after disposing the inner stream, so that a failure to report them cannot leak it: AWS streams
		// hold a slot of the S3 concurrency limit until they are disposed.

		/// <inheritdoc/>
		protected override void Dispose(bool disposing)
		{
			if (disposing && MarkDisposed())
			{
				try
				{
					if (!_leaveOpen)
					{
						_inner.Dispose();
					}
				}
				finally
				{
					_onDispose?.Invoke(this);
				}
			}
			base.Dispose(disposing);
		}

		/// <inheritdoc/>
		public override async ValueTask DisposeAsync()
		{
			if (MarkDisposed())
			{
				try
				{
					if (!_leaveOpen)
					{
						await _inner.DisposeAsync();
					}
				}
				finally
				{
					_onDispose?.Invoke(this);
				}
			}
			await base.DisposeAsync();
		}
	}
}
