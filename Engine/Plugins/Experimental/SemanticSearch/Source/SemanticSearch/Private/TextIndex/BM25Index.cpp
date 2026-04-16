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

			// Upper→Lower with multi-char prefix: "GRass" → "G" | "Rass"
			if (FChar::IsUpper(Prev) && FChar::IsLower(Curr) && (i - Start) > 1)
			{
				EmitToken(Start, i - 1);
				Start = i - 1;
				continue;
			}
			// Lower→Upper: "grass" | "Texture"
			if (FChar::IsLower(Prev) && FChar::IsUpper(Curr))
			{
				bSplit = true;
			}
			// Letter↔Digit transitions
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

	// Track unique token hashes for this document (for removal)
	TArray<uint32> UniqueTokens;
	TermFreqs.GetKeys(UniqueTokens);



	// Remove existing document if present (update case)
	if (DocLengths.Contains(ID))
	{
		// Unlock and re-lock not needed since we hold write lock
		// Inline removal logic to avoid recursive lock
		if (TArray<uint32>* ExistingTokens = DocTokens.Find(ID))
		{
			for (uint32 Hash : *ExistingTokens)
			{
				if (TArray<FPostingEntry>* Postings = PostingLists.Find(Hash))
				{
					Postings->RemoveAll([ID](const FPostingEntry& E) { return E.DocID == ID; });
					if (Postings->Num() == 0)
					{
						PostingLists.Remove(Hash);
					}
				}
			}
		}
		if (uint16* OldLen = DocLengths.Find(ID))
		{
			TotalTokenCount -= *OldLen;
		}
		DocLengths.Remove(ID);
		DocTokens.Remove(ID);
	}

	// Add to posting lists
	for (const auto& Pair : TermFreqs)
	{
		FPostingEntry Entry;
		Entry.DocID = ID;
		Entry.TermFreq = Pair.Value;
		PostingLists.FindOrAdd(Pair.Key).Add(Entry);
	}

	const uint16 DocLen = static_cast<uint16>(FMath::Min(AllTokens.Num(), (int32)MAX_uint16));
	DocLengths.Add(ID, DocLen);
	DocTokens.Add(ID, MoveTemp(UniqueTokens));
	TotalTokenCount += DocLen;
}


void FBM25Index::Remove(int64 ID)
{
	TArray<uint32>* Tokens = DocTokens.Find(ID);
	if (!Tokens)
	{
		return;
	}

	for (uint32 Hash : *Tokens)
	{
		if (TArray<FPostingEntry>* Postings = PostingLists.Find(Hash))
		{
			Postings->RemoveAll([ID](const FPostingEntry& E) { return E.DocID == ID; });
			if (Postings->Num() == 0)
			{
				PostingLists.Remove(Hash);
			}
		}
	}

	if (uint16* Len = DocLengths.Find(ID))
	{
		TotalTokenCount -= *Len;
	}
	DocLengths.Remove(ID);
	DocTokens.Remove(ID);
}

void FBM25Index::Remove(TConstArrayView<int64> IDs)
{
	if (IDs.Num() == 0)
	{
		return;
	}

	TSet<int64> IDSet;
	IDSet.Reserve(IDs.Num());
	for (int64 ID : IDs)
	{
		IDSet.Add(ID);
	}

	// Collect all token hashes affected by the removal set
	TSet<uint32> AffectedTokens;
	for (int64 ID : IDs)
	{
		if (TArray<uint32>* Tokens = DocTokens.Find(ID))
		{
			AffectedTokens.Append(*Tokens);
		}
	}

	// Single sweep: for each affected posting list, remove all matching IDs
	for (uint32 Hash : AffectedTokens)
	{
		if (TArray<FPostingEntry>* Postings = PostingLists.Find(Hash))
		{
			Postings->RemoveAll([&IDSet](const FPostingEntry& E) { return IDSet.Contains(E.DocID); });
			if (Postings->Num() == 0)
			{
				PostingLists.Remove(Hash);
			}
		}
	}

	// Update doc lengths and remove doc metadata
	for (int64 ID : IDs)
	{
		if (uint16* Len = DocLengths.Find(ID))
		{
			TotalTokenCount -= *Len;
		}
		DocLengths.Remove(ID);
		DocTokens.Remove(ID);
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
		TArray<uint32> UniqueTokens;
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

		AllDocs[i].TermFreqs.GetKeys(AllDocs[i].UniqueTokens);
		AllDocs[i].DocLen = static_cast<uint16>(FMath::Min(AllTokens.Num(), (int32)MAX_uint16));
	}

	// Phase 2: Remove existing docs if present (upsert)
	TArray<int64> ExistingIDs;
	for (int64 ID : IDs)
	{
		if (DocLengths.Contains(ID))
		{
			ExistingIDs.Add(ID);
		}
	}
	if (ExistingIDs.Num() > 0)
	{
		Remove(MakeArrayView(ExistingIDs));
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

	// Phase 4: Batch-insert into posting lists
	for (auto& [Hash, Entries] : BatchPostings)
	{
		PostingLists.FindOrAdd(Hash).Append(MoveTemp(Entries));
	}

	// Phase 5: Update doc metadata
	for (int32 i = 0; i < IDs.Num(); ++i)
	{
		if (AllDocs[i].DocLen > 0 || AllDocs[i].TermFreqs.Num() > 0)
		{
			DocLengths.Add(IDs[i], AllDocs[i].DocLen);
			DocTokens.Add(IDs[i], MoveTemp(AllDocs[i].UniqueTokens));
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

	// Collect candidate documents: union of posting lists for query tokens
	TSet<int64> Candidates;
	for (uint32 Hash : QueryTokenHashes)
	{
		if (const TArray<FPostingEntry>* Postings = PostingLists.Find(Hash))
		{
			for (const FPostingEntry& Entry : *Postings)
			{
				if (!bHasFilter || FilterSet.Contains(Entry.DocID))
				{
					Candidates.Add(Entry.DocID);
				}
			}
		}
	}

	// Score candidates
	TArray<FBM25Result> Results;
	Results.Reserve(FMath::Min(Candidates.Num(), K));

	for (int64 DocID : Candidates)
	{
		float Score = ScoreDocument(DocID, QueryTokenHashes);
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

float FBM25Index::ScoreDocument(int64 DocID, TConstArrayView<uint32> QueryTokenHashes) const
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
		const TArray<FPostingEntry>* Postings = PostingLists.Find(Hash);
		if (!Postings)
		{
			continue;
		}

		// Find this document's TF in the posting list
		uint8 TF = 0;
		for (const FPostingEntry& Entry : *Postings)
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
		const float Df = static_cast<float>(Postings->Num());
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

	// PostingLists: TMap overhead + per-entry arrays
	Bytes += PostingLists.GetAllocatedSize();
	for (const auto& [Hash, Postings] : PostingLists)
	{
		Bytes += Postings.GetAllocatedSize();
	}

	// DocLengths
	Bytes += DocLengths.GetAllocatedSize();

	// DocTokens: TMap overhead + per-doc token arrays
	Bytes += DocTokens.GetAllocatedSize();
	for (const auto& [ID, Tokens] : DocTokens)
	{
		Bytes += Tokens.GetAllocatedSize();
	}

	return Bytes;
}

void FBM25Index::Clear()
{
	PostingLists.Empty();
	DocLengths.Empty();
	DocTokens.Empty();
	TotalTokenCount = 0;
}

bool FBM25Index::Contains(int64 ID) const
{

	return DocLengths.Contains(ID);
}

bool FBM25Index::Update(int64 ID, FStringView OldPath, FStringView NewPath)
{
	TArray<uint32> OldPathTokens = Tokenizer::Tokenize(OldPath);
	TArray<uint32> NewPathTokens = Tokenizer::Tokenize(NewPath);



	if (!DocLengths.Contains(ID))
	{
		return false;
	}

	TArray<uint32>* DocTokenList = DocTokens.Find(ID);
	if (!DocTokenList)
	{
		return false;
	}

	// Remove old path token entries from posting lists
	for (uint32 Hash : OldPathTokens)
	{
		if (TArray<FPostingEntry>* Postings = PostingLists.Find(Hash))
		{
			Postings->RemoveAll([ID](const FPostingEntry& E) { return E.DocID == ID; });
			if (Postings->Num() == 0)
			{
				PostingLists.Remove(Hash);
			}
		}
		DocTokenList->Remove(Hash);
	}

	// Build term frequency map for new path tokens
	TMap<uint32, uint8> NewTermFreqs;
	for (uint32 Hash : NewPathTokens)
	{
		uint8& Freq = NewTermFreqs.FindOrAdd(Hash, 0);
		if (Freq < 255)
		{
			Freq++;
		}
	}

	// Add new path token entries to posting lists
	for (const auto& Pair : NewTermFreqs)
	{
		FPostingEntry Entry;
		Entry.DocID = ID;
		Entry.TermFreq = Pair.Value;
		PostingLists.FindOrAdd(Pair.Key).Add(Entry);
		DocTokenList->AddUnique(Pair.Key);
	}

	// Update doc length
	const int32 LenDelta = NewPathTokens.Num() - OldPathTokens.Num();
	uint16* DocLen = DocLengths.Find(ID);
	*DocLen = static_cast<uint16>(FMath::Clamp(static_cast<int32>(*DocLen) + LenDelta, 0, (int32)MAX_uint16));
	TotalTokenCount += LenDelta;

	return true;
}

void FBM25Index::Serialize(FArchive& Ar)
{


	uint32 WriteMagic = FBM25IndexHeader::Magic;
	uint32 WriteVersion = FBM25IndexHeader::Version;
	Ar << WriteMagic << WriteVersion;

	Ar << PostingLists;
	Ar << DocLengths;
	Ar << DocTokens;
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
	Ar << Index->PostingLists;
	Ar << Index->DocLengths;
	Ar << Index->DocTokens;
	Ar << Index->TotalTokenCount;

	if (Ar.IsError())
	{
		return nullptr;
	}
	return Index;
}

} // namespace UE::SemanticSearch
