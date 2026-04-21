// Copyright Epic Games, Inc. All Rights Reserved.

#include "TextIndex/BM25Index.h"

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

void Encode(TArray<uint8>& Buffer, TArray<FPostingEntry>& Entries)
{
	if (Entries.Num() == 0) { return; }

	// Sort by TF, then by DocID within each TF group
	Entries.Sort([](const FPostingEntry& A, const FPostingEntry& B)
	{
		return A.TermFreq != B.TermFreq ? A.TermFreq < B.TermFreq : A.DocID < B.DocID;
	});

	int32 i = 0;
	while (i < Entries.Num())
	{
		const uint8 TF = Entries[i].TermFreq;
		const int32 GroupStart = i;
		while (i < Entries.Num() && Entries[i].TermFreq == TF) { ++i; }
		const int32 GroupCount = i - GroupStart;

		Buffer.Add(TF);
		Varint::Write(Buffer, static_cast<uint64>(GroupCount));

		int64 PrevDocID = 0;
		for (int32 j = GroupStart; j < GroupStart + GroupCount; ++j)
		{
			const int64 Delta = Entries[j].DocID - PrevDocID;
			check(Delta >= 0);
			Varint::Write(Buffer, static_cast<uint64>(Delta));
			PrevDocID = Entries[j].DocID;
		}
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
		for (uint64 j = 0; j < GroupCount && Cursor < End; ++j)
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
	// Collect all token hashes from compacted + staging
	TSet<uint32> AllTokenHashes;
	for (const auto& [Hash, Ref] : PostingIndex)
	{
		AllTokenHashes.Add(Hash);
	}
	for (const auto& [Hash, Entries] : StagingPostings)
	{
		AllTokenHashes.Add(Hash);
	}

	// Build new compacted buffer
	TArray<uint8> NewPostingData;
	TMap<uint32, FPostingListRef> NewPostingIndex;

	// Pre-reserve estimate: ~4 bytes per entry average
	NewPostingData.Reserve(PostingData.Num() + StagingPostings.Num() * 64);

	for (uint32 Hash : AllTokenHashes)
	{
		// Merge compacted + staging entries
		TArray<FPostingEntry> Entries;
		GetMergedPostingList(Hash, Entries);

		if (Entries.Num() == 0)
		{
			continue;
		}

		FPostingListRef Ref;
		Ref.Offset = static_cast<uint32>(NewPostingData.Num());
		PostingCodec::Encode(NewPostingData, Entries);
		Ref.Length = static_cast<uint32>(NewPostingData.Num()) - Ref.Offset;

		NewPostingIndex.Add(Hash, Ref);
	}

	// Swap in new data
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
