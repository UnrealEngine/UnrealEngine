// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Runtime.CompilerServices;
using System.Text;
using System.Threading;
using System.Threading.Channels;
using System.Threading.Tasks;
using EpicGames.Core;

namespace Jupiter.DataStore;
public record CbObjectStreamHeader
{
	private const uint ExpectedMagic = 0xb7756362;
	private const uint CurrentVersion = 2;

	/// <summary>Magic, version and two reserved uints.</summary>
	internal const int HeaderSize = 4 * sizeof(uint);

	public CbObjectStreamHeader()
	{
		Magic = ExpectedMagic;
		Version = CurrentVersion;
	}

	public void WriteToStream(Stream s)
	{
		using BinaryWriter bw = new BinaryWriter(s, Encoding.ASCII, leaveOpen: true);

		bw.Write(Magic);
		bw.Write(Version);
		bw.Write(0u);
		bw.Write(0u);
	}

	public static CbObjectStreamHeader ReadHeader(Stream s)
	{
		Span<byte> buffer = stackalloc byte[HeaderSize];
		s.ReadExactly(buffer);
		ValidateHeader(buffer);
		return new CbObjectStreamHeader();
	}

	/// <summary>Validates the header of a segment already read into memory.</summary>
	internal static void ValidateHeader(ReadOnlySpan<byte> buffer)
	{
		if (buffer.Length < HeaderSize)
		{
			throw new EndOfStreamException("Incomplete cb object stream header");
		}

		// BinaryWriter, which is what wrote these, is little endian
		uint magic = BinaryPrimitives.ReadUInt32LittleEndian(buffer);
		if (magic != ExpectedMagic)
		{
			throw new InvalidStreamException("Magic did not match, stream was not a cb object stream");
		}

		uint version = BinaryPrimitives.ReadUInt32LittleEndian(buffer[sizeof(uint)..]);

		if (version != CurrentVersion)
		{
			throw new InvalidStreamException($"Unsupported version found version {version} but expected version {CurrentVersion}");
		}

		// the remaining 2 uints are reserved and ignored
	}

	public uint Version { get; set; }

	public uint Magic { get; set; }
}

internal class DataStoreObjectStreamReader(FileStream fs, int bufferSize, KeyspaceId keyspaceId, TableType type, string prefix, DataStoreSegmentId segmentId, int entryBatchSize = DataStoreObjectStreamReader.DefaultEntryBatchSize) : IDisposable, IAsyncDisposable
{
	public void Dispose()
	{
		fs.Dispose();
	}

	public async ValueTask DisposeAsync()
	{
		await fs.DisposeAsync();
	}
		
	/// <summary>
	/// How many parsed entries may sit in the channel between the parser and the consumer. Bounded so that a segment
	/// cannot pile up in memory the way the previous unbounded queue allowed, but deep enough that the consumer rarely
	/// finds it empty. The channel carries batches, so its capacity is this divided by the batch size - which only
	/// holds the ceiling if the batch size is itself no larger than the ceiling, hence the clamp below. The parser can
	/// be filling one further batch while the channel is full, so the peak is this plus one batch.
	/// </summary>
	private const int MaxEntriesInFlight = 1024;

	/// <summary>
	/// Entries handed over per channel operation. Clamped to <see cref="MaxEntriesInFlight"/>, so that batching can
	/// only change how the entries in flight are grouped and never how many there are.
	/// Set <see cref="DataStoreSettings.SegmentReadEntryBatchSize"/> to 1 to restore the previous entry-at-a-time
	/// handover exactly.
	/// </summary>
	internal const int DefaultEntryBatchSize = 64;

	private const int EntryHeaderSize = DataStorePartitionKey.Length + sizeof(int);

	private readonly int _entryBatchSize = Math.Clamp(entryBatchSize, 1, MaxEntriesInFlight);

	/// <summary>Reads a downloaded immutable segment; incomplete final entries are errors, never successful imports.</summary>
	internal async IAsyncEnumerable<(DataStorePartitionKey, byte[])> GetCompleteObjectBuffersAsync([EnumeratorCancellation] CancellationToken token)
	{
		byte[] header = new byte[EntryHeaderSize];
		await fs.ReadExactlyAsync(header.AsMemory(0, CbObjectStreamHeader.HeaderSize), token);
		CbObjectStreamHeader.ValidateHeader(header.AsSpan(0, CbObjectStreamHeader.HeaderSize));
		while (fs.Position < fs.Length)
		{
			await fs.ReadExactlyAsync(header, token);
			int length = ValidatePayloadLength(BinaryPrimitives.ReadInt32LittleEndian(header.AsSpan(DataStorePartitionKey.Length)));
			if (length > FilesystemDataStoreTableLog.MaxObjectSize)
			{
				throw new InvalidDataException("DataStore import entry exceeds the supported record size.");
			}
			if (length > fs.Length - fs.Position)
			{
				throw new EndOfStreamException("Incomplete DataStore import entry.");
			}
			byte[] payload = new byte[length];
			await fs.ReadExactlyAsync(payload, token);
			yield return (new DataStorePartitionKey(header.AsSpan(0, DataStorePartitionKey.Length)), payload);
		}
	}

	public async IAsyncEnumerable<(DataStorePartitionKey, byte[])> GetObjectBuffersAsync([EnumeratorCancellation] CancellationToken cancellationToken)
	{
		cancellationToken.ThrowIfCancellationRequested();

		// Most hydration segments fit in one read buffer. Decode those in the consumer's iterator to avoid a
		// channel, parser task and tuple batches per file. The limit is independent of the largest segment.
		long startPosition = fs.Position;
		long remainingLength = fs.Length - startPosition;
		if (remainingLength >= 0 && remainingLength <= bufferSize)
		{
			int length = (int)remainingLength;
			using IMemoryOwner<byte> owner = MemoryPool<byte>.Shared.Rent(Math.Max(1, length));
			Memory<byte> memory = owner.Memory[..length];
			int bytesRead = await fs.ReadAtLeastAsync(memory, length, throwOnEndOfStream: false, cancellationToken);

			// Length is only a hint: a writer may append or truncate on platforms where sharing does not exclude
			// it. Probe EOF before yielding anything; a changed file can then be streamed from the original position
			// without duplicating entries. A successful probe does not overwrite the buffered header.
			if (bytesRead == length && await fs.ReadAsync(owner.Memory[..1], cancellationToken) == 0)
			{
				CbObjectStreamHeader.ValidateHeader(memory.Span);
				int position = CbObjectStreamHeader.HeaderSize;
				while (length - position >= EntryHeaderSize)
				{
					cancellationToken.ThrowIfCancellationRequested();
					int payloadLength = ValidatePayloadLength(BinaryPrimitives.ReadInt32LittleEndian(memory.Span.Slice(position + DataStorePartitionKey.Length, sizeof(int))));
					if (payloadLength > length - position - EntryHeaderSize)
					{
						// The streaming reader ignores an incomplete final record at EOF. Keep that behavior here;
						// changing corruption reporting also affects whether a rebuilt partition can be published.
						break;
					}

					DataStorePartitionKey key = new DataStorePartitionKey(memory.Span.Slice(position, DataStorePartitionKey.Length));
					byte[] payload = memory.Slice(position + EntryHeaderSize, payloadLength).ToArray();
					position += EntryHeaderSize + payloadLength;
					yield return (key, payload);
				}

				yield break;
			}

			fs.Position = startPosition;
		}

		// Capacity in batches, so the entry ceiling stays at MaxEntriesInFlight however the entries are grouped.
		int capacityInBatches = Math.Max(1, MaxEntriesInFlight / _entryBatchSize);
		Channel<(DataStorePartitionKey, byte[])[]> entries = Channel.CreateBounded<(DataStorePartitionKey, byte[])[]>(new BoundedChannelOptions(capacityInBatches)
		{
			SingleWriter = true,
			SingleReader = true,
		});

		// Lets the parser be stopped when the consumer walks away, rather than parking forever on a full channel.
		using CancellationTokenSource parseCancellation = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
		Task parseTask = ParseEntriesAsync(entries.Writer, parseCancellation.Token);

		bool drained = false;
		try
		{
			// Unpacked here rather than handed on as a batch: the callers above this all want an entry at a time, and
			// re-fanning the batch back to one entry per yield measured at ~1% of the read stage. The channel is what
			// costs, not the iterator.
			await foreach ((DataStorePartitionKey Key, byte[] Payload)[] batch in entries.Reader.ReadAllAsync(cancellationToken))
			{
				for (int i = 0; i < batch.Length; i++)
				{
					yield return batch[i];
				}
			}

			drained = true;
		}
		finally
		{
			if (drained)
			{
				// Surfaces a parse failure with its own exception type. Completing the channel with the exception
				// instead would wrap it in a ChannelClosedException, which the callers do not filter on.
				await parseTask;
			}
			else
			{
				// the consumer abandoned the enumeration, so release the parser and observe how it ended
				await parseCancellation.CancelAsync();
				await ObserveAsync(parseTask);
			}
		}
	}

	/// <summary>Starts bounded I/O without invoking a consumer. The prepared read must be disposed before this reader.</summary>
	internal PreparedPayloadRead PreparePayloadRead(CancellationToken cancellationToken, MemoryPool<byte>? pool = null)
		=> new PreparedPayloadRead(this, fs, bufferSize, segmentId, pool ?? MemoryPool<byte>.Shared, cancellationToken);

	/// <summary>
	/// Owns at most two read buffers and one lazily rented split-record buffer. Prefetch owns only the first buffer.
	/// Delivery is synchronous, in replay order, and never exposes memory to a concurrently running producer.
	/// </summary>
	internal sealed class PreparedPayloadRead : IAsyncDisposable
	{
		private readonly DataStoreObjectStreamReader _reader;
		private readonly FileStream _stream;
		private readonly int _bufferSize;
		private readonly DataStoreSegmentId _segment;
		private readonly MemoryPool<byte> _pool;
		private readonly CancellationTokenSource _cancellation;
		private readonly Task<int> _initialRead;
		private IMemoryOwner<byte>? _first;
		private IMemoryOwner<byte>? _second;
		private IMemoryOwner<byte>? _scratch;
		private Task<int>? _pendingRead;
		private bool _small;
		private bool _consumed;
		private int _saved;
		private bool _continuedTail;

		internal PreparedPayloadRead(DataStoreObjectStreamReader reader, FileStream stream, int bufferSize,
			DataStoreSegmentId segment, MemoryPool<byte> pool, CancellationToken cancellationToken)
		{
			_reader = reader;
			_stream = stream;
			_bufferSize = Math.Max(EntryHeaderSize, bufferSize);
			_segment = segment;
			_pool = pool;
			_cancellation = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
			_initialRead = PrepareAsync();
		}

		private async Task<int> PrepareAsync()
		{
			CancellationToken token = _cancellation.Token;
			token.ThrowIfCancellationRequested();
			long start = _stream.Position;
			long remaining = _stream.Length - start;
			if (remaining >= 0 && remaining <= _bufferSize)
			{
				int length = (int)remaining;
				_first = _pool.Rent(Math.Max(1, length));
				int read = await _stream.ReadAtLeastAsync(_first.Memory[..length], length, throwOnEndOfStream: false, token);
				if (read == length && await _stream.ReadAsync(_first.Memory[..1], token) == 0)
				{
					// Probe before delivering anything, so a changing length can fall back without duplicate entries.
					CbObjectStreamHeader.ValidateHeader(_first.Memory.Span[..length]);
					_small = true;
					return length;
				}
				_stream.Position = start;
				_first.Dispose();
				_first = null;
			}

			_first = _pool.Rent(_bufferSize);
			int headerBytes = await _stream.ReadAtLeastAsync(_first.Memory[..CbObjectStreamHeader.HeaderSize],
				CbObjectStreamHeader.HeaderSize, throwOnEndOfStream: false, token);
			CbObjectStreamHeader.ValidateHeader(_first.Memory.Span[..headerBytes]);
			return await _stream.ReadAsync(_first.Memory[.._bufferSize], token);
		}

		internal async Task ReplayAsync(DataStorePayloadSink sink)
		{
			if (_consumed)
			{
				throw new InvalidOperationException("A prepared segment can only be replayed once.");
			}
			_consumed = true;
			int length = await _initialRead;
			CancellationToken token = _cancellation.Token;
			token.ThrowIfCancellationRequested();
			if (_small)
			{
				Consume(_first!.Memory.Span.Slice(CbObjectStreamHeader.HeaderSize, length - CbObjectStreamHeader.HeaderSize), sink, saveTail: false);
				token.ThrowIfCancellationRequested();
				return;
			}

			_second = _pool.Rent(_bufferSize);
			Memory<byte> current = _first!.Memory[.._bufferSize];
			Memory<byte> next = _second.Memory[.._bufferSize];
			try
			{
				while (length != 0)
				{
					// This read may outlive a failing sink; the finally must observe it before disposal returns memory.
					_pendingRead = _stream.ReadAsync(next, token).AsTask();
					Consume(current.Span[..length], sink, saveTail: true);
					length = await _pendingRead;
					_pendingRead = null;
					(current, next) = (next, current);
				}
				token.ThrowIfCancellationRequested();
				if (_saved != 0 && _continuedTail)
				{
					// Owned replay reports an incomplete record assembled across reads as corruption. A tail
					// starting in the final buffer remains ignored, preserving its existing EOF behavior.
					throw new InvalidStreamException("Incomplete datastore record spanning read buffers.");
				}
			}
			finally
			{
				if (_pendingRead != null)
				{
					await _cancellation.CancelAsync();
					await ObserveAsync(_pendingRead);
					_pendingRead = null;
				}
			}
			// An incomplete tail confined to the final buffer does not produce an entry.
		}

		private void Consume(ReadOnlySpan<byte> bytes, DataStorePayloadSink sink, bool saveTail)
		{
			CancellationToken token = _cancellation.Token;
			while (!bytes.IsEmpty)
			{
				token.ThrowIfCancellationRequested();
				if (_saved != 0)
				{
					_continuedTail = true;
					Span<byte> scratch = _scratch!.Memory.Span[.._bufferSize];
					int required = EntryHeaderSize;
					if (_saved >= EntryHeaderSize)
					{
						required += _reader.ValidatePayloadLength(BinaryPrimitives.ReadInt32LittleEndian(scratch.Slice(DataStorePartitionKey.Length, sizeof(int))));
					}
					if (_saved == _bufferSize && required > _saved)
					{
						throw new InvalidStreamException("Record exceeds the bounded datastore read buffer.");
					}
					int take = Math.Min(bytes.Length, Math.Min(required - _saved, _bufferSize - _saved));
					bytes[..take].CopyTo(scratch[_saved..]);
					_saved += take;
					bytes = bytes[take..];
					if (_saved < EntryHeaderSize)
					{
						continue;
					}
					int payloadLength = _reader.ValidatePayloadLength(BinaryPrimitives.ReadInt32LittleEndian(scratch.Slice(DataStorePartitionKey.Length, sizeof(int))));
					if (_saved < EntryHeaderSize + payloadLength)
					{
						continue;
					}
					Deliver(scratch[.._saved], payloadLength, sink);
					_saved = 0;
					continue;
				}

				if (bytes.Length >= EntryHeaderSize)
				{
					int payloadLength = _reader.ValidatePayloadLength(BinaryPrimitives.ReadInt32LittleEndian(bytes.Slice(DataStorePartitionKey.Length, sizeof(int))));
					if (payloadLength <= bytes.Length - EntryHeaderSize)
					{
						Deliver(bytes, payloadLength, sink);
						bytes = bytes[(EntryHeaderSize + payloadLength)..];
						continue;
					}
				}
				if (saveTail)
				{
					_scratch ??= _pool.Rent(_bufferSize);
					bytes.CopyTo(_scratch.Memory.Span);
					_saved = bytes.Length;
					_continuedTail = false;
				}
				return;
			}
		}

		private void Deliver(ReadOnlySpan<byte> entry, int length, DataStorePayloadSink sink)
		{
			DataStorePartitionKey key = new DataStorePartitionKey(entry[..DataStorePartitionKey.Length]);
			// No parser catch surrounds this call: consumer failures keep their original type and identity.
			sink.Invoke(_segment, key, entry.Slice(EntryHeaderSize, length));
		}

		public async ValueTask DisposeAsync()
		{
			await _cancellation.CancelAsync();
			await ObserveAsync(_initialRead);
			if (_pendingRead != null)
			{
				await ObserveAsync(_pendingRead);
			}
			_scratch?.Dispose();
			_second?.Dispose();
			_first?.Dispose();
			_cancellation.Dispose();
		}
	}

	/// <summary>Rejects negative and overflowing lengths before either parser slices a payload.</summary>
	private int ValidatePayloadLength(int length)
	{
		if (length < 0 || length > Int32.MaxValue - EntryHeaderSize)
		{
			throw new InvalidStreamException($"Invalid payload size {length} for keyspace {keyspaceId} type {type} prefix {prefix} for segment {segmentId}");
		}

		return length;
	}

	/// <summary>Awaits a task only to observe its outcome - the caller is already unwinding for another reason.</summary>
	private static async Task ObserveAsync(Task task)
	{
		try
		{
			await task;
		}
		catch (Exception)
		{
			// whatever stopped the consumer is the interesting failure, not how the parser reacted to being cancelled
		}
	}

	/// <summary>
	/// Reads the segment and publishes each entry it decodes. Writing into a bounded channel gives the parser
	/// backpressure: it runs ahead of the consumer only as far as the channel is deep, and blocks instead of buffering
	/// the whole segment.
	/// </summary>
	private async Task ParseEntriesAsync(ChannelWriter<(DataStorePartitionKey, byte[])[]> writer, CancellationToken cancellationToken)
	{
		// Filled as entries are decoded and handed over once full. Replaced rather than reused on handover, because
		// the consumer reads it after the write returns.
		(DataStorePartitionKey, byte[])[] batch = new (DataStorePartitionKey, byte[])[_entryBatchSize];
		int batchCount = 0;

		async ValueTask PublishAsync(DataStorePartitionKey key, byte[] payload)
		{
			batch[batchCount++] = (key, payload);
			if (batchCount == _entryBatchSize)
			{
				await writer.WriteAsync(batch, cancellationToken);
				batch = new (DataStorePartitionKey, byte[])[_entryBatchSize];
				batchCount = 0;
			}
		}

		try
		{
			using IMemoryOwner<byte> owner = MemoryPool<byte>.Shared.Rent(bufferSize);
			Memory<byte> savedMem = owner.Memory;
			int amountOfMemorySaved = 0;

			CbObjectStreamHeader header = CbObjectStreamHeader.ReadHeader(fs);
			// make sure its version 2
			Debug.Assert(header.Version == 2);

			// The smallest entry is 24 bytes - a 20 byte key plus the 4 byte payload length, with an empty payload (a
			// tombstone) - so 23 bytes is the most that can be left without a complete entry being present.
			// Requiring more than 24 here used to leave a trailing tombstone in the saved
			// buffer forever, silently resurrecting a deleted record on every replay.
			const int LargestIncompleteEntrySize = 23;

			// double buffered read all bytes of the stream, publishing objects as we find them
			await fs.ReadAllBytesAsync(bufferSize, async (mem) =>
			{
				int bytesRemaining = mem.Length;
				if (amountOfMemorySaved != 0)
				{
					// had partial read in the previous iteration, combining the two buffers together to form a complete object
					using IMemoryOwner<byte> tempMemory = MemoryPool<byte>.Shared.Rent(bufferSize);

					int remainingRoomInBuffer = Math.Min(bytesRemaining, bufferSize - amountOfMemorySaved);
					savedMem[..amountOfMemorySaved].CopyTo(tempMemory.Memory);
					mem[0..remainingRoomInBuffer].CopyTo(tempMemory.Memory[amountOfMemorySaved..]);
					int usedInTempMemory = amountOfMemorySaved + remainingRoomInBuffer;

					MemoryReader reader = new MemoryReader(tempMemory.Memory[..usedInTempMemory]);
					DataStorePartitionKey key = new DataStorePartitionKey(reader.ReadFixedLengthBytes(20));
					int length = ValidatePayloadLength(reader.ReadInt32());
					int payloadSize = 20 + 4 + length;
					Debug.Assert(payloadSize <= FilesystemDataStoreTableLog.MaxObjectSize);

					if (length > reader.RemainingMemory.Length)
					{
						// fewer bytes left then what the encoded payload length is, indicates the file was not flushed correctly or that we haven't read it all
						// Reported as an InvalidStreamException like every other corruption in here so that the replay can
						// isolate this segment rather than having a plain Exception abort the whole log.
						throw new InvalidStreamException($"Payload size was {length} but only had {reader.RemainingMemory.Length} in stream for keyspace {keyspaceId} type {type} prefix {prefix} for segment {segmentId}");
					}

					byte[] b = reader.ReadFixedLengthBytes(length).ToArray();

					int bytesFromNewMemory = payloadSize - amountOfMemorySaved;
					await PublishAsync(key, b);

					mem = mem[bytesFromNewMemory..];
					amountOfMemorySaved = 0;
					bytesRemaining -= bytesFromNewMemory;
				}

				while (bytesRemaining > LargestIncompleteEntrySize)
				{
					MemoryReader reader = new MemoryReader(mem);
					DataStorePartitionKey key = new DataStorePartitionKey(reader.ReadFixedLengthBytes(20));
					int length = ValidatePayloadLength(reader.ReadInt32());

					int payloadSize = 20 + 4 + length;
					Debug.Assert(payloadSize <= FilesystemDataStoreTableLog.MaxObjectSize);
					// if the expected payload size is larger than what is left in the buffer we have made a partial read and need the next chunk
					if (payloadSize > bytesRemaining)
					{
						// partial read, we need to save these bytes for the next iteration
						mem[..bytesRemaining].CopyTo(savedMem);
						amountOfMemorySaved = bytesRemaining;
						bytesRemaining = 0;
						break;
					}
					else
					{
						byte[] b = reader.ReadFixedLengthBytes(length).ToArray();

						// full object read
						bytesRemaining -= payloadSize;

						await PublishAsync(key, b);
						mem = mem[payloadSize..];
					}
				}

				if (bytesRemaining != 0)
				{
					// partial read, we need to save these bytes for the next iteration
					mem[..bytesRemaining].CopyTo(savedMem);
					amountOfMemorySaved = bytesRemaining;
				}
			}, cancellationToken);
		}
		catch (ArgumentOutOfRangeException e)
		{
			throw new InvalidStreamException($"Exception raised when reading data store object stream for keyspace {keyspaceId} type {type} prefix {prefix} for segment {segmentId}", e);
		}
		finally
		{
			// Hand over whatever is in the partial batch before releasing the consumer. This runs on the failure path
			// too, and deliberately so: entry-at-a-time handover published an entry the moment it was decoded, so a
			// segment that faults part way through still delivered everything read before the fault. Flushing here
			// keeps that, rather than silently losing up to a batch of entries from a segment that is already going to
			// be reported as unreadable.
			//
			// Cancellable, and that is load bearing rather than tidiness. The channel is routinely full at end of
			// parse, and a consumer that walks away stops draining it - while waiting on this very task inside its own
			// dispose. An uncancellable write here parks with nobody left to make room and nobody left to complete the
			// channel, which is a deadlock rather than a lost batch. Testing the token before writing instead does not
			// help: the check and the consumer's cancellation are concurrent, so the write can start just after the
			// check passes.
			if (batchCount != 0)
			{
				try
				{
					await writer.WriteAsync(batch[..batchCount], cancellationToken);
				}
				catch (OperationCanceledException)
				{
					// nobody is left to read it. Swallowed because this is a finally: letting it out would replace the
					// InvalidStreamException the caller filters on with one it does not.
				}
			}

			// always release the consumer, however this ended - the outcome travels on this method's Task
			writer.Complete();
		}
	}
}

internal class InvalidStreamException(string msg, Exception? e = null) : Exception(msg, e);