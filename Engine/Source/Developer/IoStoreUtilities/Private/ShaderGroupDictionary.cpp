// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ShaderGroupDictionary.h"
#include "Hash/xxhash.h"

inline constexpr int32 GDictionaryChunkMin = 24;
inline constexpr int32 GDictionaryChunkMax = 512;
inline constexpr uint64 GDictionaryChunkMask = 0x7F;
inline constexpr uint64 GDictionaryGearSeed = 0x9E3779B97F4A7C15ull;
inline constexpr uint64 GDictionaryGearMix = 0xBF58476D1CE4E5B9ull;

struct FDictionaryChunk
{
	/** Occurrences across the samples */
	int32 Count = 0;

	/** Chunk length in bytes */
	int32 Length = 0;

	/** Sample holding the chunk */
	int32 Sample = 0;

	/** Chunk start within the sample */
	int32 Offset = 0;
};

struct FDictionaryPick
{
	/** Chunk identity */
	uint64 Hash = 0;

	/** Bytes saved by holding the chunk once */
	int64 Score = 0;
};

static uint64 GearValue(int32 Byte)
{
	uint64 Value = (static_cast<uint64>(Byte) + 1) * GDictionaryGearSeed;
	Value ^= Value >> 29;
	Value *= GDictionaryGearMix;
	Value ^= Value >> 32;

	return Value;
}

static void CountChunks(const TArray<uint8>& Sample, int32 SampleIndex, const uint64* Gear, TMap<uint64, FDictionaryChunk>& Chunks)
{
	int32 Start = 0;
	uint64 Rolling = 0;

	for (int32 i = 0; i < Sample.Num(); i++)
	{
		Rolling = (Rolling << 1) + Gear[Sample[i]];

		const int32 Length = i - Start + 1;
		const bool bBoundary = Length >= GDictionaryChunkMin && (Rolling & GDictionaryChunkMask) == 0;
		if (!bBoundary && Length < GDictionaryChunkMax && i + 1 < Sample.Num())
		{
			continue;
		}

		const uint64 Hash = FXxHash64::HashBuffer(Sample.GetData() + Start, Length).Hash;
		FDictionaryChunk& Chunk = Chunks.FindOrAdd(Hash);
		if (Chunk.Count == 0)
		{
			Chunk.Length = Length;
			Chunk.Sample = SampleIndex;
			Chunk.Offset = Start;
		}
		Chunk.Count++;

		Start = i + 1;
		Rolling = 0;
	}
}

void TrainShaderGroupDictionary(const TArray<TArray<uint8>>& Samples, int64 TargetBytes, TArray<uint8>& OutDictionary)
{
	uint64 Gear[256];
	for (int32 i = 0; i < 256; i++)
	{
		Gear[i] = GearValue(i);
	}

	TMap<uint64, FDictionaryChunk> Chunks;
	for (int32 i = 0; i < Samples.Num(); i++)
	{
		CountChunks(Samples[i], i, Gear, Chunks);
	}

	// Repeated chunks ranked by the bytes they save
	TArray<FDictionaryPick> Picks;
	for (const TPair<uint64, FDictionaryChunk>& Pair : Chunks)
	{
		if (Pair.Value.Count > 1)
		{
			Picks.Add({ Pair.Key, static_cast<int64>(Pair.Value.Count - 1) * Pair.Value.Length });
		}
	}

	Picks.Sort([](const FDictionaryPick& A, const FDictionaryPick& B) { return A.Score > B.Score; });

	TArray<const FDictionaryChunk*> Selected;
	int64 SelectedBytes = 0;
	for (const FDictionaryPick& Pick : Picks)
	{
		if (SelectedBytes >= TargetBytes)
		{
			break;
		}

		const FDictionaryChunk& Chunk = Chunks[Pick.Hash];
		Selected.Add(&Chunk);
		SelectedBytes += Chunk.Length;
	}

	// Sample order keeps neighbouring chunks contiguous so matches can run across them
	Selected.Sort([](const FDictionaryChunk& A, const FDictionaryChunk& B) { return A.Sample != B.Sample ? A.Sample < B.Sample : A.Offset < B.Offset; });

	OutDictionary.Reset();
	OutDictionary.Reserve(SelectedBytes);
	for (const FDictionaryChunk* Chunk : Selected)
	{
		OutDictionary.Append(Samples[Chunk->Sample].GetData() + Chunk->Offset, Chunk->Length);
	}
}
