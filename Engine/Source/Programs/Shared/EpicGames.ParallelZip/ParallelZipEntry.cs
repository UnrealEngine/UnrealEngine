// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO.Compression;
using EpicGames.Core;

namespace EpicGames.ParallelZip;

/// <summary>
/// A single file to be added to an archive by <see cref="ParallelZipWriter"/>.
/// </summary>
/// <param name="File">File to read the contents from</param>
/// <param name="Name">Name of the entry within the archive. Must use forward slashes as directory separators.</param>
/// <param name="ExternalAttributes">
/// Value for the entry's external attributes field. The upper sixteen bits carry the Unix mode, and setting them is what
/// marks the entry as Unix made, which is in turn what makes a reader honour them; leaving this at zero records no
/// ownership or permissions at all. A mode belongs here in full, including its file type bits, since one without them
/// describes a file of no type. Note that this is independent of the platform writing the archive: mode bits set here
/// from a Windows host are recorded and honoured just the same.
/// </param>
/// <param name="CompressionLevel">
/// How hard to compress this entry. The format records the method per entry, so this can differ from one to the next, and
/// it is worth setting deliberately: <see cref="System.IO.Compression.CompressionLevel.Fastest"/> emits fixed Huffman
/// blocks and never falls back to uncompressed ones, so it makes already compressed content around 5.5% larger. Passing
/// <see cref="System.IO.Compression.CompressionLevel.NoCompression"/> for content that will not compress, such as
/// packaged game data or media, produces a smaller archive for less work than trying.
/// </param>
public readonly record struct ParallelZipEntry(
	FileReference File,
	string Name,
	int ExternalAttributes = 0,
	CompressionLevel CompressionLevel = CompressionLevel.Fastest);
