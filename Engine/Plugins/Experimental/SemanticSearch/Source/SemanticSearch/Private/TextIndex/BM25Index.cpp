// Copyright Epic Games, Inc. All Rights Reserved.

#include "TextIndex/BM25Index.h"

#include "Algo/Sort.h"
#include "Async/ParallelFor.h"
#include "Misc/Crc.h"
#include "Misc/Char.h"

namespace UE::SemanticSearch
{

struct FBM25IndexHeader
{
	static constexpr uint32 Magic = 0x424D3235; // "BM25"
	static constexpr uint32 Version = 1;
};

// ---------------------------------------------------------------------------
// Varint encoding for delta-compressed DocIDs
// ---------------------------------------------------------------------------

namespace Varint
{

void Write(TArray<uint8>& Buffer, uint64 Value)
{
	while (Value >= 0x80)
	{
		Buffer.Add(static_cast<uint8>(Value & 0x7F) | 0x80);
		Value >>= 7;
	}
	Buffer.Add(static_cast<uint8>(Value));
}

// Raw-pointer variant: caller is responsible for ensuring >= 10 bytes of capacity
// from Cursor. Returns the cursor advanced past the last byte written. Used inside
// Encode where we AddUninitialized(worst_case) upfront and then emit without
// re-checking capacity per byte.
FORCEINLINE uint8* WritePtr(uint8* Cursor, uint64 Value)
{
	while (Value >= 0x80)
	{
		*Cursor++ = static_cast<uint8>(Value & 0x7F) | 0x80;
		Value >>= 7;
	}
	*Cursor++ = static_cast<uint8>(Value);
	return Cursor;
}

uint64 Read(const uint8*& Cursor, const uint8* End)
{
	uint64 Result = 0;
	uint32 Shift = 0;
	while (Cursor < End)
	{
		uint8 Byte = *Cursor++;
		Result |= static_cast<uint64>(Byte & 0x7F) << Shift;
		if ((Byte & 0x80) == 0)
		{
			return Result;
		}
		Shift += 7;
	}
	return Result;
}

} // namespace Varint

// ---------------------------------------------------------------------------
// Posting list encoding/decoding
//
// Format: [FreqGroup]*
// FreqGroup = { uint8 TF, varint Count, varint Delta0, varint Delta1, ... }
// DocIDs are sorted ascending within each TF group and delta-encoded.
// ---------------------------------------------------------------------------

namespace PostingCodec
{


/**
 * Sort a single TF bucket by DocID ascending. Below the threshold we defer to
 * Algo::Sort (introsort is cache-hot and branch-tolerant on small ranges). 
 * Above it we use an 8-bit LSB radix sort since it performs better on our randomly distributed hashes
 *
 * `Scratch` must point to at least `NumEntries` FPostingEntry slots disjoint from `Data`.
 */
static void SortBucketByDocID(FPostingEntry* Data, int32 NumEntries, FPostingEntry* Scratch)
{
	// Tuned for random-key workloads; below this, introsort tends to win on
	// small-N cache behavior. Revisit if bucket size distribution changes.
	constexpr int32 RadixThreshold = 128;

	if (NumEntries < RadixThreshold)
	{
		Algo::Sort(MakeArrayView(Data, NumEntries),
			[](const FPostingEntry& Lhs, const FPostingEntry& Rhs)
			{
				return Lhs.DocID < Rhs.DocID;
			});
		return;
	}

	FPostingEntry* Source = Data;
	FPostingEntry* Dest = Scratch;

	for (int32 Pass = 0; Pass < 8; ++Pass)
	{
		const int32 Shift = Pass * 8;

		uint32 PassCounts[256] = {};
		for (int32 EntryIndex = 0; EntryIndex < NumEntries; ++EntryIndex)
		{
			const uint32 Digit = static_cast<uint32>((static_cast<uint64>(Source[EntryIndex].DocID) >> Shift) & 0xFFu);
			++PassCounts[Digit];
		}

		uint32 Sum = 0;
		for (int32 DigitIndex = 0; DigitIndex < 256; ++DigitIndex)
		{
			const uint32 DigitCount = PassCounts[DigitIndex];
			PassCounts[DigitIndex] = Sum;
			Sum += DigitCount;
		}

		for (int32 EntryIndex = 0; EntryIndex < NumEntries; ++EntryIndex)
		{
			const uint32 Digit = static_cast<uint32>((static_cast<uint64>(Source[EntryIndex].DocID) >> Shift) & 0xFFu);
			Dest[PassCounts[Digit]++] = Source[EntryIndex];
		}

		Swap(Source, Dest);
	}
	// 8 is even, so Source ends up pointing back at Data
}

void Encode(TArray<uint8>& Buffer,
	TConstArrayView<FPostingEntry> Entries,
	TArray<FPostingEntry>& SortScratch,
	TArray<FPostingEntry>& RadixScratch)
{
	const int32 NumEntries = Entries.Num();
	if (NumEntries == 0)
	{
		return;
	}

	// Geometric-growth Reserve (Max(Max*2, Required)) so aggregate realloc stays O(NumEntries)
	const int64 Required = static_cast<int64>(Buffer.Num())
		+ static_cast<int64>(NumEntries) * 10
		+ 256 * 11;
	if (Buffer.Max() < Required)
	{
		Buffer.Reserve(FMath::Max<int64>(Buffer.Max() * 2, Required));
	}

	// Counting sort on TermFreq: TF is uint8 has a very low entropy in practice
	uint32 Counts[256] = {};
	for (int32 EntryIndex = 0; EntryIndex < NumEntries; ++EntryIndex)
	{
		++Counts[Entries[EntryIndex].TermFreq];
	}

	// Exclusive prefix sum -> bucket start offsets within SortScratch.
	uint32 Offsets[256];
	{
		uint32 Sum = 0;
		for (int32 TFValue = 0; TFValue < 256; ++TFValue)
		{
			Offsets[TFValue] = Sum;
			Sum += Counts[TFValue];
		}
	}

	// Partition entries into SortScratch by TF in a single linear pass.
	SortScratch.SetNumUninitialized(NumEntries, EAllowShrinking::No);
	RadixScratch.SetNumUninitialized(NumEntries, EAllowShrinking::No);
	uint32 PartitionCursor[256];
	FMemory::Memcpy(PartitionCursor, Offsets, sizeof(PartitionCursor));
	for (int32 EntryIndex = 0; EntryIndex < NumEntries; ++EntryIndex)
	{
		const FPostingEntry& Entry = Entries[EntryIndex];
		SortScratch[PartitionCursor[Entry.TermFreq]++] = Entry;
	}

	FPostingEntry* const RadixScratchBase = RadixScratch.GetData();

	// Emit each non-empty TF bucket in ascending TF order.
	for (int32 TFValue = 0; TFValue < 256; ++TFValue)
	{
		const uint32 GroupCount = Counts[TFValue];
		if (GroupCount == 0)
		{
			continue;
		}

		FPostingEntry* GroupBegin = SortScratch.GetData() + Offsets[TFValue];
		SortBucketByDocID(GroupBegin, static_cast<int32>(GroupCount), RadixScratchBase + Offsets[TFValue]);

		// Reserve worst-case bytes for this bucket (1 TF + 10 varint count + 10 per delta),
		// write via raw pointer to skip per-byte TArray::Add capacity checks, then trim to
		// actual bytes written. The outer Reserve above guarantees this AddUninitialized
		// never reallocates.
		const int32 WorstCaseBytes = 11 + 10 * static_cast<int32>(GroupCount);
		const int32 WriteStart = Buffer.AddUninitialized(WorstCaseBytes);
		uint8* const BufferBegin = Buffer.GetData();
		uint8* WriteCursor = BufferBegin + WriteStart;

		*WriteCursor++ = static_cast<uint8>(TFValue);
		WriteCursor = Varint::WritePtr(WriteCursor, static_cast<uint64>(GroupCount));

		int64 PrevDocID = 0;
		for (uint32 EntryIndex = 0; EntryIndex < GroupCount; ++EntryIndex)
		{
			const int64 Delta = GroupBegin[EntryIndex].DocID - PrevDocID;
			check(Delta >= 0);
			WriteCursor = Varint::WritePtr(WriteCursor, static_cast<uint64>(Delta));
			PrevDocID = GroupBegin[EntryIndex].DocID;
		}

		const int32 ActualBytes = static_cast<int32>(WriteCursor - (BufferBegin + WriteStart));
		Buffer.SetNum(WriteStart + ActualBytes, EAllowShrinking::No);
	}
}

void Decode(const uint8* Data, uint32 Length, TArray<FPostingEntry>& OutEntries)
{
	const uint8* Cursor = Data;
	const uint8* End = Data + Length;

	while (Cursor < End)
	{
		const uint8 TF = *Cursor++;
		const uint64 GroupCount = Varint::Read(Cursor, End);

		int64 PrevDocID = 0;
		for (uint64 EntryIndex = 0; EntryIndex < GroupCount && Cursor < End; ++EntryIndex)
		{
			const int64 Delta = static_cast<int64>(Varint::Read(Cursor, End));
			PrevDocID += Delta;

			FPostingEntry Entry;
			Entry.DocID = PrevDocID;
			Entry.TermFreq = TF;
			OutEntries.Add(Entry);
		}
	}
}

} // namespace PostingCodec

// ---------------------------------------------------------------------------
// Tokenizer
// ---------------------------------------------------------------------------

namespace Tokenizer
{

uint32 HashToken(FStringView Token)
{
	return FCrc::StrCrc32(Token.GetData(), Token.Len());
}

const TSet<uint32>& GetStopWordHashes()
{
	static TSet<uint32> Hashes;
	if (Hashes.Num() == 0)
	{
		static const TCHAR* StopWords[] = {
			TEXT("the"), TEXT("is"), TEXT("in"), TEXT("on"), TEXT("at"),
			TEXT("to"), TEXT("a"), TEXT("an"), TEXT("and"), TEXT("or"),
			TEXT("of"), TEXT("for"), TEXT("with"), TEXT("this"), TEXT("that"),
			TEXT("by"), TEXT("be"), TEXT("was"), TEXT("were"), TEXT("it"),
			TEXT("as"), TEXT("from"), TEXT("but"), TEXT("if"), TEXT("then"),
			TEXT("out"), TEXT("so"), TEXT("such"), TEXT("when"), TEXT("which"),
			TEXT("while"), TEXT("are"), TEXT("has"), TEXT("have"), TEXT("had"),
			TEXT("not"), TEXT("no"), TEXT("can"), TEXT("will"), TEXT("do"),
		};
		for (const TCHAR* Word : StopWords)
		{
			Hashes.Add(HashToken(FStringView(Word)));
		}
	}
	return Hashes;
}

// Split a single part on CamelCase boundaries, output lowercase token hashes.
void SplitCamelCase(FStringView Part, TArray<uint32>& OutHashes, const TSet<uint32>& StopHashes)
{
	const int32 Len = Part.Len();
	if (Len == 0)
	{
		return;
	}

	const TCHAR* Data = Part.GetData();
	int32 Start = 0;

	auto EmitToken = [Data, &OutHashes, &StopHashes](int32 TokenStart, int32 TokenEnd)
	{
		if (TokenEnd <= TokenStart)
		{
			return;
		}
		// Build lowercase token and hash it
		FString Lower;
		Lower.Reserve(TokenEnd - TokenStart);
		for (int32 j = TokenStart; j < TokenEnd; ++j)
		{
			Lower.AppendChar(FChar::ToLower(Data[j]));
		}
		uint32 Hash = HashToken(Lower);
		if (!StopHashes.Contains(Hash))
		{
			OutHashes.Add(Hash);
		}
	};

	for (int32 i = 1; i <= Len; ++i)
	{
		bool bSplit = (i == Len);

		if (!bSplit)
		{
			const TCHAR Prev = Data[i - 1];
			const TCHAR Curr = Data[i];

			// Upper->Lower with multi-char prefix: "GRass" -> "G" | "Rass"
			if (FChar::IsUpper(Prev) && FChar::IsLower(Curr) && (i - Start) > 1)
			{
				EmitToken(Start, i - 1);
				Start = i - 1;
				continue;
			}
			// Lower->Upper: "grass" | "Texture"
			if (FChar::IsLower(Prev) && FChar::IsUpper(Curr))
			{
				bSplit = true;
			}
			// Letter<->Digit transitions
			if (FChar::IsDigit(Prev) != FChar::IsDigit(Curr))
			{
				bSplit = true;
			}
		}

		if (bSplit && i > Start)
		{
			EmitToken(Start, i);
			Start = i;
		}
	}
}

TArray<uint32> Tokenize(FStringView Text)
{
	TArray<uint32> TokenHashes;
	const TSet<uint32>& StopHashes = GetStopWordHashes();

	const int32 Len = Text.Len();
	const TCHAR* Data = Text.GetData();
	int32 Start = -1;

	// Phase 1: split on non-alphanumeric (underscore is separator)
	for (int32 i = 0; i <= Len; ++i)
	{
		bool bIsWordChar = (i < Len) && FChar::IsAlnum(Data[i]);

		if (bIsWordChar)
		{
			if (Start < 0)
			{
				Start = i;
			}
		}
		else if (Start >= 0)
		{
			// Phase 2: CamelCase split this part
			SplitCamelCase(FStringView(Data + Start, i - Start), TokenHashes, StopHashes);
			Start = -1;
		}
	}

	return TokenHashes;
}

} // namespace Tokenizer

// ---------------------------------------------------------------------------
// FBM25Index implementation
// ---------------------------------------------------------------------------

void FBM25Index::DecodePostingList(const uint8* Data, uint32 Length, TArray<FPostingEntry>& OutEntries)
{
	PostingCodec::Decode(Data, Length, OutEntries);
}

void FBM25Index::GetMergedPostingList(uint32 TokenHash, TArray<FPostingEntry>& OutEntries) const
{
	// Staging is kept clean eagerly (Add/Remove purge stale entries), so
	// staging DocIDs are always authoritative and override compacted entries.
	TSet<int64> StagingDocIDs;

	// Staging entries — trusted as-is
	if (const TArray<FPostingEntry>* Staging = StagingPostings.Find(TokenHash))
	{
		for (const FPostingEntry& E : *Staging)
		{
			StagingDocIDs.Add(E.DocID);
			OutEntries.Add(E);
		}
	}

	// Compacted entries — skip any DocID that has a staging override or is removed.
	// RemovedIDs only masks compacted entries; staging is purged eagerly.
	if (const FPostingListRef* Ref = PostingIndex.Find(TokenHash))
	{
		TArray<FPostingEntry> Decoded;
		DecodePostingList(PostingData.GetData() + Ref->Offset, Ref->Length, Decoded);
		for (const FPostingEntry& E : Decoded)
		{
			if (!StagingDocIDs.Contains(E.DocID) && !RemovedIDs.Contains(E.DocID))
			{
				OutEntries.Add(E);
			}
		}
	}
}

void FBM25Index::Add(int64 ID, FStringView AssetPath, FStringView Caption, TConstArrayView<FString> Keywords)
{
	// Tokenize all fields
	TArray<uint32> AllTokens;
	AllTokens.Append(Tokenizer::Tokenize(AssetPath));
	AllTokens.Append(Tokenizer::Tokenize(Caption));
	for (const FString& Keyword : Keywords)
	{
		AllTokens.Append(Tokenizer::Tokenize(Keyword));
	}

	if (AllTokens.Num() == 0)
	{
		return;
	}

	// Build term frequency map
	TMap<uint32, uint8> TermFreqs;
	for (uint32 Hash : AllTokens)
	{
		uint8& Freq = TermFreqs.FindOrAdd(Hash, 0);
		if (Freq < 255)
		{
			Freq++;
		}
	}

	// If this document already exists, invalidate old entries
	if (DocLengths.Contains(ID))
	{
		if (uint16* OldLen = DocLengths.Find(ID))
		{
			TotalTokenCount -= *OldLen;
		}
		DocLengths.Remove(ID);

		// Mark removed so compacted entries are masked in GetMergedPostingList
		RemovedIDs.Add(ID);

		// Purge old staging entries for this DocID
		for (auto& [Hash, Entries] : StagingPostings)
		{
			Entries.RemoveAll([ID](const FPostingEntry& E) { return E.DocID == ID; });
		}
	}

	// Add to staging posting lists
	for (const auto& Pair : TermFreqs)
	{
		FPostingEntry Entry;
		Entry.DocID = ID;
		Entry.TermFreq = Pair.Value;
		StagingPostings.FindOrAdd(Pair.Key).Add(Entry);
	}

	const uint16 DocLen = static_cast<uint16>(FMath::Min(AllTokens.Num(), (int32)MAX_uint16));
	DocLengths.Add(ID, DocLen);
	TotalTokenCount += DocLen;
}

void FBM25Index::Remove(int64 ID)
{
	if (!DocLengths.Contains(ID))
	{
		return;
	}

	if (uint16* Len = DocLengths.Find(ID))
	{
		TotalTokenCount -= *Len;
	}
	DocLengths.Remove(ID);

	// Mask compacted entries
	RemovedIDs.Add(ID);

	// Purge staging entries eagerly
	for (auto& [Hash, Entries] : StagingPostings)
	{
		Entries.RemoveAll([ID](const FPostingEntry& E) { return E.DocID == ID; });
	}
}

void FBM25Index::Remove(TConstArrayView<int64> IDs)
{
	for (int64 ID : IDs)
	{
		Remove(ID);
	}
}

void FBM25Index::Add(TConstArrayView<int64> IDs, TConstArrayView<FString> Paths,
	TConstArrayView<FString> Captions, const TArray<TArray<FString>>& AllKeywords)
{
	check(IDs.Num() == Paths.Num() && IDs.Num() == Captions.Num() && IDs.Num() == AllKeywords.Num());

	if (IDs.Num() == 0)
	{
		return;
	}

	// Phase 1: Tokenize all documents, build per-doc term frequencies
	struct FDocData
	{
		TMap<uint32, uint8> TermFreqs;
		uint16 DocLen = 0;
	};
	TArray<FDocData> AllDocs;
	AllDocs.SetNum(IDs.Num());

	for (int32 i = 0; i < IDs.Num(); ++i)
	{
		TArray<uint32> AllTokens;
		AllTokens.Append(Tokenizer::Tokenize(Paths[i]));
		AllTokens.Append(Tokenizer::Tokenize(Captions[i]));
		for (const FString& Kw : AllKeywords[i])
		{
			AllTokens.Append(Tokenizer::Tokenize(Kw));
		}

		if (AllTokens.Num() == 0)
		{
			continue;
		}

		// Build term frequency map
		for (uint32 Hash : AllTokens)
		{
			uint8& Freq = AllDocs[i].TermFreqs.FindOrAdd(Hash, 0);
			if (Freq < 255)
			{
				Freq++;
			}
		}

		AllDocs[i].DocLen = static_cast<uint16>(FMath::Min(AllTokens.Num(), (int32)MAX_uint16));
	}

	// Phase 2: Invalidate existing docs — mask compacted entries and purge old staging
	TSet<int64> ReAddedIDs;
	for (int64 ID : IDs)
	{
		if (DocLengths.Contains(ID))
		{
			if (uint16* OldLen = DocLengths.Find(ID))
			{
				TotalTokenCount -= *OldLen;
			}
			DocLengths.Remove(ID);
			RemovedIDs.Add(ID);
			ReAddedIDs.Add(ID);
		}
	}

	// Purge old staging entries for re-added DocIDs in one pass
	if (ReAddedIDs.Num() > 0)
	{
		for (auto& [Hash, Entries] : StagingPostings)
		{
			Entries.RemoveAll([&ReAddedIDs](const FPostingEntry& E) { return ReAddedIDs.Contains(E.DocID); });
		}
	}

	// Phase 3: Collect all (token_hash -> entries) across all docs
	TMap<uint32, TArray<FPostingEntry>> BatchPostings;
	for (int32 i = 0; i < IDs.Num(); ++i)
	{
		for (const auto& [Hash, Freq] : AllDocs[i].TermFreqs)
		{
			FPostingEntry Entry;
			Entry.DocID = IDs[i];
			Entry.TermFreq = Freq;
			BatchPostings.FindOrAdd(Hash).Add(Entry);
		}
	}

	// Phase 4: Batch-insert into staging posting lists
	for (auto& [Hash, Entries] : BatchPostings)
	{
		StagingPostings.FindOrAdd(Hash).Append(MoveTemp(Entries));
	}

	// Phase 5: Update doc metadata
	for (int32 i = 0; i < IDs.Num(); ++i)
	{
		if (AllDocs[i].DocLen > 0 || AllDocs[i].TermFreqs.Num() > 0)
		{
			DocLengths.Add(IDs[i], AllDocs[i].DocLen);
			TotalTokenCount += AllDocs[i].DocLen;
		}
	}
}

TArray<FBM25Result> FBM25Index::Search(FStringView Query, int32 K, TConstArrayView<int64> IDFilter) const
{
	TArray<uint32> QueryTokenHashes = Tokenizer::Tokenize(Query);
	if (QueryTokenHashes.Num() == 0)
	{
		return {};
	}

	const int32 NumDocs = DocLengths.Num();
	if (NumDocs == 0)
	{
		return {};
	}

	// Build filter set if provided
	TSet<int64> FilterSet;
	if (IDFilter.Num() > 0)
	{
		FilterSet.Reserve(IDFilter.Num());
		for (int64 ID : IDFilter)
		{
			FilterSet.Add(ID);
		}
	}
	const bool bHasFilter = FilterSet.Num() > 0;

	// Collect candidate documents: union of merged posting lists for query tokens
	// Cache merged lists for reuse during scoring (avoids rebuilding per candidate)
	TMap<uint32, TArray<FPostingEntry>> MergedLists;
	TSet<int64> Candidates;
	for (uint32 Hash : QueryTokenHashes)
	{
		TArray<FPostingEntry>& Merged = MergedLists.FindOrAdd(Hash);
		GetMergedPostingList(Hash, Merged);
		for (const FPostingEntry& Entry : Merged)
		{
			if (!bHasFilter || FilterSet.Contains(Entry.DocID))
			{
				Candidates.Add(Entry.DocID);
			}
		}
	}

	// Score candidates
	TArray<FBM25Result> Results;
	Results.Reserve(FMath::Min(Candidates.Num(), K));

	for (int64 DocID : Candidates)
	{
		float Score = ScoreDocument(DocID, QueryTokenHashes, MergedLists);
		if (Score > 0.0f)
		{
			FBM25Result Result;
			Result.ID = DocID;
			Result.Score = Score;
			Results.Add(Result);
		}
	}

	// Sort descending by score
	Results.Sort([](const FBM25Result& R1, const FBM25Result& R2) { return R1.Score > R2.Score; });

	if (Results.Num() > K)
	{
		Results.SetNum(K);
	}

	return Results;
}

float FBM25Index::ScoreDocument(int64 DocID, TConstArrayView<uint32> QueryTokenHashes,
	const TMap<uint32, TArray<FPostingEntry>>& MergedLists) const
{
	const uint16* DocLenPtr = DocLengths.Find(DocID);
	if (!DocLenPtr)
	{
		return 0.0f;
	}

	const float DL = static_cast<float>(*DocLenPtr);
	const int32 NumDocs = DocLengths.Num();
	const float AvgDL = (NumDocs > 0) ? static_cast<float>(TotalTokenCount) / NumDocs : 1.0f;

	float Score = 0.0f;

	for (uint32 Hash : QueryTokenHashes)
	{
		const TArray<FPostingEntry>* MergedPtr = MergedLists.Find(Hash);
		if (!MergedPtr || MergedPtr->Num() == 0)
		{
			continue;
		}
		const TArray<FPostingEntry>& Merged = *MergedPtr;

		// Find this document's TF in the merged posting list
		uint8 TF = 0;
		for (const FPostingEntry& Entry : Merged)
		{
			if (Entry.DocID == DocID)
			{
				TF = Entry.TermFreq;
				break;
			}
		}
		if (TF == 0)
		{
			continue;
		}

		// IDF: log((N - df + 0.5) / (df + 0.5) + 1)
		const float Df = static_cast<float>(Merged.Num());
		const float N = static_cast<float>(NumDocs);
		const float IDFScore = FMath::Loge((N - Df + 0.5f) / (Df + 0.5f) + 1.0f);

		// BM25 score for this term
		const float TermFreq = static_cast<float>(TF);
		const float Numerator = IDFScore * TermFreq * (K1 + 1.0f);
		const float Denominator = TermFreq + K1 * (1.0f - B + B * (DL / AvgDL));
		Score += Numerator / Denominator;
	}

	return Score;
}

int64 FBM25Index::GetCount() const
{
	return DocLengths.Num();
}

int64 FBM25Index::EstimateMemoryBytes() const
{
	int64 Bytes = 0;

	// Compacted posting data
	Bytes += PostingData.GetAllocatedSize();
	Bytes += PostingIndex.GetAllocatedSize();

	// Staging posting lists
	Bytes += StagingPostings.GetAllocatedSize();
	for (const auto& [Hash, Postings] : StagingPostings)
	{
		Bytes += Postings.GetAllocatedSize();
	}

	// RemovedIDs
	Bytes += RemovedIDs.GetAllocatedSize();

	// DocLengths
	Bytes += DocLengths.GetAllocatedSize();

	return Bytes;
}

void FBM25Index::Clear()
{
	PostingData.Empty();
	PostingIndex.Empty();
	StagingPostings.Empty();
	RemovedIDs.Empty();
	DocLengths.Empty();
	TotalTokenCount = 0;
}

bool FBM25Index::Contains(int64 ID) const
{
	return DocLengths.Contains(ID);
}

// ---------------------------------------------------------------------------
// Compaction
// ---------------------------------------------------------------------------

void FBM25Index::Compact()
{
	TArray<uint8> NewPostingData;
	TMap<uint32, FPostingListRef> NewPostingIndex;

	/**
	 * Size the output buffer against the actual work : preserved compacted bytes
	 * + ~10 bytes per staging entry (varint worst case) + ~16 bytes of per-token
	 * header overhead.
	 */
	int64 TotalStagingEntries = 0;
	for (const TPair<uint32, TArray<FPostingEntry>>& StagingPair : StagingPostings)
	{
		TotalStagingEntries += StagingPair.Value.Num();
	}
	const int64 DesiredBytes = static_cast<int64>(PostingData.Num())
		+ TotalStagingEntries * 10
		+ static_cast<int64>(StagingPostings.Num()) * 16;

	NewPostingData.Reserve(DesiredBytes);

	const bool bHasRemovals = RemovedIDs.Num() > 0;

	// One work item per token. Per-item Entries and Output are owned by the struct
	// so the parallel encode phase has no shared mutable state. The fast-copy path
	// is handled in phase 3 without an encode.
	struct FEncodeWork
	{
		uint32 Hash = 0;
		TArray<FPostingEntry> Entries;
		TArray<uint8> Output;
		uint32 FastCopyOffset = 0;
		uint32 FastCopyLength = 0;
		bool bFastCopy = false;
	};

	TArray<FEncodeWork> WorkItems;
	WorkItems.Reserve(PostingIndex.Num() + StagingPostings.Num());

	// Phase 1 (serial): for each token, decode its compacted posting list, drop entries overridden by staging (via the StagingDocIDs scratch set) or listed in RemovedIDs, then append the staging entries into Work.Entries.
	TArray<FPostingEntry> Decoded;
	TSet<int64> StagingDocIDs;

	for (const TPair<uint32, FPostingListRef>& PostingPair : PostingIndex)
	{
		const uint32 Hash = PostingPair.Key;
		const FPostingListRef& Ref = PostingPair.Value;

		const TArray<FPostingEntry>* Staging = StagingPostings.Find(Hash);

		FEncodeWork& Work = WorkItems.AddDefaulted_GetRef();
		Work.Hash = Hash;

		// Fast path: nothing touches this list, schedule a byte-copy for phase 3.
		if (Staging == nullptr && !bHasRemovals)
		{
			Work.bFastCopy = true;
			Work.FastCopyOffset = Ref.Offset;
			Work.FastCopyLength = Ref.Length;
			continue;
		}

		Decoded.Reset();
		StagingDocIDs.Reset();

		if (Staging != nullptr)
		{
			for (const FPostingEntry& E : *Staging)
			{
				StagingDocIDs.Add(E.DocID);
			}
		}

		DecodePostingList(PostingData.GetData() + Ref.Offset, Ref.Length, Decoded);
		const bool bCheckStaging = StagingDocIDs.Num() > 0;
		Work.Entries.Reserve(Decoded.Num() + (Staging ? Staging->Num() : 0));
		for (const FPostingEntry& E : Decoded)
		{
			if (bCheckStaging && StagingDocIDs.Contains(E.DocID))
			{
				continue;
			}
			if (bHasRemovals && RemovedIDs.Contains(E.DocID))
			{
				continue;
			}
			Work.Entries.Add(E);
		}

		if (Staging != nullptr)
		{
			Work.Entries.Append(*Staging);
		}
	}

	// Staging - only tokens(no compacted counterpart).
	for (TPair<uint32, TArray<FPostingEntry>>& StagingPair : StagingPostings)
	{
		const uint32 Hash = StagingPair.Key;
		TArray<FPostingEntry>& Staging = StagingPair.Value;

		if (Staging.Num() == 0 || PostingIndex.Contains(Hash))
		{
			continue;
		}

		FEncodeWork& Work = WorkItems.AddDefaulted_GetRef();
		Work.Hash = Hash;

		// MoveTemp the TArray out of the map. StagingPostings is Reset() at the end of Compact
		Work.Entries = MoveTemp(Staging);
	}

	// Phase 2 (parallel): Encodings, each worker gets their own scratch buffer to save time, Unbalanced to allow work stealing.
	// It might be slower in some small data set but it is worth it for the large wall time gains in larger datasets
	struct FEncodeTaskContext
	{
		TArray<FPostingEntry> SortScratch;
		TArray<FPostingEntry> RadixScratch;
	};
	TArray<FEncodeTaskContext> TaskContexts;

	ParallelForWithTaskContext(TaskContexts, WorkItems.Num(),
		[&WorkItems](FEncodeTaskContext& Context, int32 Idx)
		{
			FEncodeWork& Work = WorkItems[Idx];
			if (Work.bFastCopy || Work.Entries.Num() == 0)
			{
				return;
			}
			PostingCodec::Encode(Work.Output, Work.Entries, Context.SortScratch, Context.RadixScratch);
		},
		EParallelForFlags::Unbalanced);

	// Phase 3 (serial): concatenate per-token outputs into NewPostingData and build the final index. 
	NewPostingIndex.Reserve(WorkItems.Num());
	for (const FEncodeWork& Work : WorkItems)
	{
		FPostingListRef NewRef;
		NewRef.Offset = static_cast<uint32>(NewPostingData.Num());

		if (Work.bFastCopy)
		{
			NewRef.Length = Work.FastCopyLength;
			NewPostingData.Append(PostingData.GetData() + Work.FastCopyOffset, Work.FastCopyLength);
		}
		else if (Work.Output.Num() > 0)
		{
			NewRef.Length = static_cast<uint32>(Work.Output.Num());
			NewPostingData.Append(Work.Output);
		}
		else
		{
			// Removed-only token — nothing left to emit.
			continue;
		}

		NewPostingIndex.Add(Work.Hash, NewRef);
	}

	PostingData = MoveTemp(NewPostingData);
	PostingIndex = MoveTemp(NewPostingIndex);
	StagingPostings.Reset();
	RemovedIDs.Reset();
}

bool FBM25Index::IsCompacted() const
{
	return StagingPostings.Num() == 0 && RemovedIDs.Num() == 0;
}

// ---------------------------------------------------------------------------
// Serialization
// ---------------------------------------------------------------------------

void FBM25Index::Serialize(FArchive& Ar)
{
	// Ensure data is compacted before writing
	Compact();

	uint32 WriteMagic = FBM25IndexHeader::Magic;
	uint32 WriteVersion = FBM25IndexHeader::Version;
	Ar << WriteMagic << WriteVersion;

	// Consolidated posting buffer
	Ar << PostingData;

	// Posting index
	int32 NumEntries = PostingIndex.Num();
	Ar << NumEntries;
	for (auto& [Hash, Ref] : PostingIndex)
	{
		uint32 MutableHash = Hash;
		Ar << MutableHash << Ref.Offset << Ref.Length;
	}

	Ar << DocLengths;
	Ar << TotalTokenCount;
}

TUniquePtr<FBM25Index> FBM25Index::Deserialize(FArchive& Ar)
{
	uint32 Magic = 0;
	uint32 Version = 0;
	Ar << Magic << Version;
	if (Magic != FBM25IndexHeader::Magic || Version != FBM25IndexHeader::Version)
	{
		return nullptr;
	}

	TUniquePtr<FBM25Index> Index = MakeUnique<FBM25Index>();

	Ar << Index->PostingData;

	int32 NumEntries = 0;
	Ar << NumEntries;
	Index->PostingIndex.Reserve(NumEntries);
	for (int32 i = 0; i < NumEntries; ++i)
	{
		uint32 Hash = 0;
		FPostingListRef Ref;
		Ar << Hash << Ref.Offset << Ref.Length;
		Index->PostingIndex.Add(Hash, Ref);
	}

	Ar << Index->DocLengths;
	Ar << Index->TotalTokenCount;

	if (Ar.IsError())
	{
		return nullptr;
	}
	return Index;
}

} // namespace UE::SemanticSearch
