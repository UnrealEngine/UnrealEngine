// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ShaderHashResolver.h"

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/StringView.h"
#include "Misc/Char.h"
#include "Misc/Paths.h"
#include "ShaderAuditSession.h"
#include "ShaderBytecodeDatabase.h"
#include "ShaderCodeArchive.h"
#include "ShaderPlatformHashes.h"
#include "ShaderMapAssetAssociation.h"
#include "String/HexToBytes.h"

namespace UE::ShaderAudit
{
	template <typename FunctionType>
	static void ForEachHexToken(const FString& Text, FunctionType&& Function)
	{
		int32 Start = 0;
		for (int32 Index = 0; Index <= Text.Len(); ++Index)
		{
			if (Index < Text.Len() && !FChar::IsWhitespace(Text[Index]) && Text[Index] != TEXT(',') && Text[Index] != TEXT('+'))
			{
				continue;
			}
			const FStringView Token(*Text + Start, Index - Start);
			bool bIsHex = !Token.IsEmpty();
			for (TCHAR Character : Token)
			{
				bIsHex &= FChar::IsHexDigit(Character);
			}
			if (bIsHex)
			{
				Function(Token);
			}
			Start = Index + 1;
		}
	}

	TArray<FShaderHash> ParseShaderHashes(const FString& Text)
	{
		TArray<FShaderHash> Hashes;
		TSet<FShaderHash> Seen;
		ForEachHexToken(Text, [&Hashes, &Seen](FStringView Token)
		{
			if (Token.Len() == FShaderHash::GetStringLen())
			{
				FShaderHash Hash;
				Hash.FromString(Token);
				bool bAlreadySeen = false;
				Seen.Add(Hash, &bAlreadySeen);
				if (!bAlreadySeen)
				{
					Hashes.Add(Hash);
				}
			}
		});
		return Hashes;
	}

	TArray<TArray<uint8>> ParsePlatformShaderHashes(const FString& Text)
	{
		TArray<TArray<uint8>> Hashes;
		ForEachHexToken(Text, [&Hashes](FStringView Token)
		{
			// No length filter: a token only matches a platform hash of the same byte count, whatever its size.
			if (Token.Len() % 2 == 0)
			{
				// Each byte is written as two hex digits.
				TArray<uint8> Hash;
				Hash.SetNumUninitialized(Token.Len() / 2);
				UE::String::HexToBytes(Token, Hash.GetData());
				Hashes.AddUnique(MoveTemp(Hash));
			}
		});
		return Hashes;
	}

	static bool HasStableKey(const FShaderAuditSession& Session, const FShaderHash& Hash)
	{
		const int32* UniqueShaderId = Session.ShaderHashToIndex.Find(Hash);
		return UniqueShaderId && Session.UniqueShaders[*UniqueShaderId].HasSHKEntry();
	}

	TArray<FShaderHashResolution> ResolveShaderHashes(const FShaderAuditSession& Session, TConstArrayView<FShaderHash> Hashes)
	{
		TArray<FShaderHashResolution> Results;
		TMap<FShaderHash, TArray<int32>> Wanted;
		for (const FShaderHash& Hash : Hashes)
		{
			Wanted.FindOrAdd(Hash).Add(Results.Num());
			FShaderHashResolution& Result = Results.AddDefaulted_GetRef();
			Result.Hash = Hash;
			if (HasStableKey(Session, Hash))
			{
				Result.Source = EShaderHashSource::StableKey;
			}
			if (Session.BytecodeDatabase)
			{
				if (const FShaderBytecodeInfo* Info = Session.BytecodeDatabase->Find(Hash))
				{
					Result.Frequency = Info->Frequency;
					Result.CompressedSize = Info->CompressedSize;
				}
			}
		}
		if (!Session.BytecodeDatabase || Hashes.IsEmpty())
		{
			return Results;
		}

		TArray<FShaderPlatformHash> PlatformHashes;
		ComputePlatformShaderHashes(*Session.BytecodeDatabase, Hashes, PlatformHashes);
		for (FShaderPlatformHash& PlatformHash : PlatformHashes)
		{
			for (int32 ResultIndex : Wanted.FindChecked(PlatformHash.OutputHash))
			{
				Results[ResultIndex].PlatformHash = PlatformHash.PlatformHash;
				Results[ResultIndex].PlatformHashSecondary = PlatformHash.PlatformHashSecondary;
				Results[ResultIndex].SymbolNames = PlatformHash.SymbolNames;
			}
		}

		TArray<TSet<FShaderHash>> SiblingHashes;
		SiblingHashes.SetNum(Results.Num());

		struct FArchivePathKeyFuncs : TDefaultMapHashableKeyFuncs<FString, const FSerializedShaderArchive*, false>
		{
			static bool Matches(KeyInitType A, KeyInitType B)
			{
				return A.Equals(B, PLATFORM_MICROSOFT ? ESearchCase::IgnoreCase : ESearchCase::CaseSensitive);
			}
		};
		const auto GetSourcePath = [](const FShaderArchiveSource& Source)
		{
			FString Path = FPaths::ConvertRelativePathToFull(Source.FilePath);
			FPaths::RemoveDuplicateSlashes(Path);
			return Path;
		};
		const TArray<FShaderArchiveSource>& Sources = Session.BytecodeDatabase->GetArchives();
		TMap<FString, const FSerializedShaderArchive*, FDefaultSetAllocator, FArchivePathKeyFuncs> LatestMetadata;
		LatestMetadata.Reserve(Sources.Num());
		// Reattachment replaces metadata for the same path, not associations from other archives.
		for (const FShaderArchiveSource& Source : Sources)
		{
			if (!Source.FilePath.IsEmpty())
			{
				LatestMetadata.Add(GetSourcePath(Source), Source.Metadata);
			}
		}

		// Consume each path once, preserving its first position in the source order.
		for (const FShaderArchiveSource& Source : Sources)
		{
			// Non-file inputs are independent snapshots; their display names are not source identities.
			const FSerializedShaderArchive* Metadata = Source.Metadata;
			if (!Source.FilePath.IsEmpty() && !LatestMetadata.RemoveAndCopyValue(GetSourcePath(Source), Metadata))
			{
				continue;
			}
			if (!Metadata)
			{
				continue;
			}
			const FSerializedShaderArchive& Archive = *Metadata;

			const TConstArrayView<FShaderHash> ShaderHashes = Archive.GetShaderHashes();
			TMap<uint32, const TArray<int32>*> Hits;
			for (int32 Index = 0; Index < ShaderHashes.Num(); ++Index)
			{
				if (const TArray<int32>* ResultIndices = Wanted.Find(ShaderHashes[Index]))
				{
					Hits.Add(static_cast<uint32>(Index), ResultIndices);
					for (int32 ResultIndex : *ResultIndices)
					{
						Results[ResultIndex].Archives.AddUnique(Source.DisplayName);
					}
				}
			}
			if (Hits.IsEmpty())
			{
				continue;
			}

			const TConstArrayView<FShaderMapEntry> Maps = Archive.GetShaderMapEntries();
			const TConstArrayView<FShaderHash> MapHashes = Archive.GetShaderMapHashes();
			const TConstArrayView<uint32> ShaderIndices = Archive.GetShaderIndices();
			TArray<int32> MapResults;
			for (int32 MapIndex = 0; MapIndex < Maps.Num(); ++MapIndex)
			{
				const FShaderMapEntry& Map = Maps[MapIndex];
				MapResults.Reset();
				const TConstArrayView<uint32> Members = ShaderIndices.Slice(Map.ShaderIndicesOffset, Map.NumShaders);
				for (uint32 ShaderIndex : Members)
				{
					if (const TArray<int32>* const* ResultIndices = Hits.Find(ShaderIndex))
					{
						MapResults.Append(**ResultIndices);
					}
				}
				for (int32 ResultIndex : MapResults)
				{
					FShaderHashResolution& Result = Results[ResultIndex];
					Result.ShaderMapHashes.AddUnique(MapHashes[MapIndex]);
#if WITH_EDITORONLY_DATA
					if (const FShaderMapAssetPaths* Assets = Archive.GetShaderMapAssetAssociations().FindShaderMap(MapHashes[MapIndex]))
					{
						for (FName Asset : *Assets)
						{
							Result.AssetPaths.AddUnique(Asset);
						}
					}
#endif
					for (uint32 ShaderIndex : Members)
					{
						const FShaderHash& SiblingHash = ShaderHashes[ShaderIndex];
						if (SiblingHash != Result.Hash && HasStableKey(Session, SiblingHash))
						{
							SiblingHashes[ResultIndex].Add(SiblingHash);
						}
					}
				}
			}
		}

		TMap<FShaderHash, TArray<int32>> ResultsBySiblingHash;
		for (int32 ResultIndex = 0; ResultIndex < Results.Num(); ++ResultIndex)
		{
			for (const FShaderHash& SiblingHash : SiblingHashes[ResultIndex])
			{
				ResultsBySiblingHash.FindOrAdd(SiblingHash).Add(ResultIndex);
			}
		}
		if (!ResultsBySiblingHash.IsEmpty())
		{
			for (int32 Index = 0; Index < Session.StableShaderKeyAndValueArray.Num(); ++Index)
			{
				if (const TArray<int32>* ResultIndices = ResultsBySiblingHash.Find(Session.StableShaderKeyAndValueArray[Index].OutputHash))
				{
					for (int32 ResultIndex : *ResultIndices)
					{
						Results[ResultIndex].SiblingStableKeyIndices.Add(Index);
					}
				}
			}
		}

		for (FShaderHashResolution& Result : Results)
		{
			if (Result.Source == EShaderHashSource::StableKey)
			{
				continue;
			}
			if (!Result.AssetPaths.IsEmpty())
			{
				Result.Source = EShaderHashSource::ShaderMapAssetInfo;
			}
			else if (!Result.SiblingStableKeyIndices.IsEmpty())
			{
				Result.Source = EShaderHashSource::ShaderMapSiblings;
			}
			else if (!Result.Archives.IsEmpty())
			{
				Result.Source = EShaderHashSource::ArchiveOnly;
			}
		}
		return Results;
	}
}

