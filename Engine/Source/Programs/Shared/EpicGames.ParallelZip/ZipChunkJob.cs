// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO.Compression;

namespace EpicGames.ParallelZip;

/// <summary>
/// Describes one block of an entry. Written by the reader, read by whichever worker picks the block up.
/// </summary>
/// <param name="SharedFile">Handle to the entry's file, shared with its other blocks</param>
/// <param name="FileOffset">Offset of this block within that file</param>
/// <param name="Length">Number of uncompressed bytes in this block</param>
/// <param name="IsLastChunk">Whether this is the entry's final block, which is the one that terminates its deflate stream</param>
/// <param name="Store">Whether the entry is stored rather than deflated</param>
/// <param name="Level">How hard to compress this block, which is a property of the entry it belongs to</param>
internal readonly record struct ZipChunkJob(
	ZipSharedFileHandle SharedFile,
	long FileOffset,
	int Length,
	bool IsLastChunk,
	bool Store,
	CompressionLevel Level);
