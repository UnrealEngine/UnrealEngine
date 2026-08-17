// Copyright Epic Games, Inc. All Rights Reserved.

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
	private const int HeaderSize = 4 * sizeof(uint);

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
		CbObjectStreamHeader header = new CbObjectStreamHeader();

		Span<byte> buffer = stackalloc byte[HeaderSize];
		s.ReadExactly(buffer);

		// BinaryWriter, which is what wrote these, is little endian
		uint magic = BinaryPrimitives.ReadUInt32LittleEndian(buffer);
		if (magic != ExpectedMagic)
		{
			throw new InvalidStreamException("Magic did not match, stream was not a cb object stream");
		}

		header.Magic = magic;

		uint version = BinaryPrimitives.ReadUInt32LittleEndian(buffer[sizeof(uint)..]);
		header.Version = version;

		if (version != CurrentVersion)
		{
			throw new InvalidStreamException($"Unsupported version found version {version} but expected version {CurrentVersion}");
		}

		// the remaining 2 uints are reserved and ignored

		return header;
	}

	public uint Version { get; set; }

	public uint Magic { get; set; }
}

internal class DataStoreObjectStreamReader(FileStream fs, int bufferSize, KeyspaceId keyspaceId, TableType type, string prefix, DataStoreSegmentId segmentId) : IDisposable, IAsyncDisposable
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
	/// How many parsed entries may sit between the parser and the consumer. Bounded so that a segment cannot pile up in
	/// memory the way the previous unbounded queue allowed, but deep enough that the consumer rarely finds it empty.
	/// </summary>
	private const int EntryChannelCapacity = 1024;

	public async IAsyncEnumerable<(DataStorePartitionKey, byte[])> GetObjectBuffersAsync([EnumeratorCancellation] CancellationToken cancellationToken)
	{
		Channel<(DataStorePartitionKey, byte[])> entries = Channel.CreateBounded<(DataStorePartitionKey, byte[])>(new BoundedChannelOptions(EntryChannelCapacity)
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
			await foreach ((DataStorePartitionKey key, byte[] payload) in entries.Reader.ReadAllAsync(cancellationToken))
			{
				yield return (key, payload);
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
	private async Task ParseEntriesAsync(ChannelWriter<(DataStorePartitionKey, byte[])> writer, CancellationToken cancellationToken)
	{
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
					int length = reader.ReadInt32();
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
					await writer.WriteAsync((key, b), cancellationToken);

					mem = mem[bytesFromNewMemory..];
					amountOfMemorySaved = 0;
					bytesRemaining -= bytesFromNewMemory;
				}

				while (bytesRemaining > LargestIncompleteEntrySize)
				{
					MemoryReader reader = new MemoryReader(mem);
					DataStorePartitionKey key = new DataStorePartitionKey(reader.ReadFixedLengthBytes(20));
					int length = reader.ReadInt32();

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

						await writer.WriteAsync((key, b), cancellationToken);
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
			// always release the consumer, however this ended - the outcome travels on this method's Task
			writer.Complete();
		}
	}
}

internal class InvalidStreamException(string msg, Exception? e = null) : Exception(msg, e);