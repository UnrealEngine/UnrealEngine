// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Buffers;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Runtime.CompilerServices;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Serialization;

namespace Jupiter.DataStore;
public record CbObjectStreamHeader
{
	private const uint ExpectedMagic = 0xb7756362;
	private const uint CurrentVersion = 1;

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

		using BinaryReader br = new BinaryReader(s, Encoding.ASCII, leaveOpen: true);
		uint magic = br.ReadUInt32();
		if (magic != ExpectedMagic)
		{
			throw new InvalidStreamException("Magic did not match, stream was not a cb object stream");
		}

		header.Magic = magic;

		uint version = br.ReadUInt32();
		header.Version = version;

		if (version != CurrentVersion)
		{
			throw new InvalidStreamException($"Unsupported version found version {{version}} but expected version {CurrentVersion}");
		}

		// skip the 2 reserved uints
		uint reserved0 = br.ReadUInt32();
		uint reserved1 = br.ReadUInt32();

		return header;
	}

	public uint Version { get; set; }

	public uint Magic { get; set; }
}
internal class CbObjectStreamReader : IDisposable, IAsyncDisposable
{
	private readonly FileStream _fs;
	private readonly int _bufferSize;
	private readonly string _debugFileName;

	public CbObjectStreamReader(string debugFileName, FileStream fs, int bufferSize)
	{
		_debugFileName = debugFileName;
		_fs = fs;
		_bufferSize = bufferSize;
	}

	public void Dispose()
	{
		_fs.Dispose();
	}

	public async ValueTask DisposeAsync()
	{
		await _fs.DisposeAsync();
	}
		
	public async IAsyncEnumerable<byte[]> GetObjectBuffersAsync([EnumeratorCancellation] CancellationToken cancellationToken)
	{
		using IMemoryOwner<byte> owner = MemoryPool<byte>.Shared.Rent(_bufferSize);
		Memory<byte> savedMem = owner.Memory;
		int amountOfMemorySaved = 0;

		CbObjectStreamHeader header = CbObjectStreamHeader.ReadHeader(_fs);
		// make sure its version 1
		Debug.Assert(header.Version == 1);

		int objectsFound = 0;

		// we need at least 10 bytes to be sure we have enough space to fit the payload varint
		const int NeededBytesRemaining = 10;

		// double buffered read all bytes of the stream, enqueuing objects as we find them
		ConcurrentQueue<byte[]> objects = new ConcurrentQueue<byte[]>(); 
		Task readTask = _fs.ReadAllBytesAsync(_bufferSize, (mem) =>
		{
			int bytesRemaining = mem.Length;
			if (amountOfMemorySaved != 0)
			{
				// had partial read in the previous iteration, combining the two buffers together to form a complete object
				using IMemoryOwner<byte> tempMemory = MemoryPool<byte>.Shared.Rent(_bufferSize);

				int remainingRoomInBuffer = bytesRemaining - amountOfMemorySaved;
				savedMem[..amountOfMemorySaved].CopyTo(tempMemory.Memory);
				mem[0..remainingRoomInBuffer].CopyTo(tempMemory.Memory[amountOfMemorySaved..]);

				CbField field = new CbField(tempMemory.Memory);
				int fieldSize = field.GetSize();
				Debug.Assert(fieldSize <= FilesystemDataStoreTableLog.MaxObjectSize);
				Debug.Assert(CbFieldUtils.IsArray(field.TypeWithFlags));
				Debug.Assert(field.AsArray().Count == 2);
				Debug.Assert(!CbFieldUtils.HasFieldName(field.TypeWithFlags));

				int bytesFromNewMemory = fieldSize - amountOfMemorySaved;

				objects.Enqueue(tempMemory.Memory[..fieldSize].ToArray());
				objectsFound++;

				mem = mem[bytesFromNewMemory..];
				amountOfMemorySaved = 0;
				bytesRemaining -= bytesFromNewMemory;
			}

			while (bytesRemaining > NeededBytesRemaining)
			{
				CbField field = new CbField(mem);
				int fieldSize = field.GetSize();
				int payloadSize = (int)field.GetPayloadSize();

				if (!CbFieldUtils.IsArray(field.TypeWithFlags))
				{
					// TODO: Skip the object?
					// TODO: Invalid stream, stop reading it, we should log a bunch of errors here
					//_logger.ErrorFormat("Invalid stream when reading {Path}", _debugFileName);
					throw new InvalidStreamException($"Invalid stream at path: {_debugFileName}");
				}
				Debug.Assert(fieldSize <= FilesystemDataStoreTableLog.MaxObjectSize);
				Debug.Assert(CbFieldUtils.IsArray(field.TypeWithFlags));
				Debug.Assert(!CbFieldUtils.HasFieldName(field.TypeWithFlags));
				// if the payload size is smaller than the buffer or if the reported field size is the same or larger than the payload we have a partial read
				// as the field should always be the payload plus a byte for the type (field size is reported in relation to the buffer we had)
				if (payloadSize > bytesRemaining || payloadSize >= fieldSize)
				{
					// partial read, we need to save these bytes for the next iteration
					mem[..bytesRemaining].CopyTo(savedMem);
					amountOfMemorySaved = bytesRemaining;
					bytesRemaining = 0;
					break;
				}
				else
				{
					// full object read
					bytesRemaining -= fieldSize;

					objects.Enqueue(mem[..fieldSize].ToArray());
					objectsFound++;
					mem = mem[fieldSize..];
				}
			}

			if (bytesRemaining != 0)
			{
				// partial read, we need to save these bytes for the next iteration
				mem[..bytesRemaining].CopyTo(savedMem);
				amountOfMemorySaved = bytesRemaining;
			}

			return Task.CompletedTask;
		}, cancellationToken);

		while (true)
		{
			while (objects.TryDequeue(out byte[]? b))
			{
				if (cancellationToken.IsCancellationRequested)
				{
					break;
				}

				yield return b;
			}

			if (cancellationToken.IsCancellationRequested)
			{
				break;
			}
			// once all current objects have been processed wait a while before attempting again
			await Task.WhenAny(readTask, Task.Delay(1, cancellationToken));

			if (readTask.IsCompleted)
			{
				break;
			}
		}

		await readTask;

		// process any remaining objects
		while (objects.TryDequeue(out byte[]? b))
		{
			if (cancellationToken.IsCancellationRequested)
			{
				break;
			}

			yield return b;
		}
	}
}

internal class InvalidStreamException(string msg) : Exception(msg);