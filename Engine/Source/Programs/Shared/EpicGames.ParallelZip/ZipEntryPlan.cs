// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO.Compression;
using EpicGames.Core;

namespace EpicGames.ParallelZip;

/// <summary>
/// Everything about an entry that is known before any of its data has been read, plus the CRC and compressed size filled
/// in by the writer once its blocks have all been consumed.
/// </summary>
internal sealed class ZipEntryPlan
{
	public FileReference File { get; init; } = null!;
	public byte[] NameBytes { get; init; } = null!;
	public int ExternalAttributes { get; init; }
	public long Length { get; init; }
	public int ChunkCount { get; init; }
	public ushort Method { get; init; }
	public CompressionLevel Level { get; init; }
	public ushort Flags { get; init; }
	public ushort DosTime { get; init; }
	public ushort DosDate { get; init; }
	public bool Zip64Local { get; init; }

	public long LocalHeaderOffset { get; set; }
	public uint Crc { get; set; }
	public long CompressedSize { get; set; }
}
