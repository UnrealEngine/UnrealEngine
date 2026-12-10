// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace EpicGames.ParallelZip;

/// <summary>
/// What a worker produced for one block. Written by the worker, read by the writer. The compressed bytes themselves stay
/// in the slot's reused output buffer rather than being copied out.
/// </summary>
/// <param name="Crc">CRC of the block's uncompressed bytes</param>
/// <param name="OutputLength">Number of bytes of the slot's output buffer that the writer should emit</param>
internal readonly record struct ZipChunkResult(uint Crc, int OutputLength);
