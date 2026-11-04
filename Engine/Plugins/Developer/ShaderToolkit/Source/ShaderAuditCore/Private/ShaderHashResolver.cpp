// Copyright Epic Games, Inc. All Rights Reserved.

#include "ShaderHashResolver.h"

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/StringView.h"
#include "HAL/FileManager.h"
#include "Logging/LogMacros.h"
#include "Misc/Char.h"
#include "Misc/Paths.h"
#include "Serialization/Archive.h"
#include "ShaderAuditSession.h"
#include "ShaderBytecodeDatabase.h"
#include "ShaderCodeArchive.h"
#include "ShaderCodeLibrary.h"
#include "ShaderPlatformHashes.h"
#include "ShaderMapAssetAssociation.h"
#include "String/HexToBytes.h"
#include "Templates/UniquePtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogShaderHashResolver, Log, All);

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

		for (const FShaderArchiveSource& Source : Session.BytecodeDatabase->GetArchives())
		{
			TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*Source.FilePath));
			FSerializedShaderArchive Archive;
			if (!Reader || !FSerializedShaderArchive::SerializeHeaderVersion(*Reader))
			{
				UE_LOGF(LogShaderHashResolver, Warning, "Cannot read shader archive header: %ls", *Source.FilePath);
				continue;
			}
			Archive.Serialize(*Reader);
			if (Reader->IsError())
			{
				UE_LOGF(LogShaderHashResolver, Warning, "Malformed shader archive header: %ls", *Source.FilePath);
				continue;
			}
			Reader->Close();
			Reader.Reset();

			const TConstArrayView<FShaderHash> ShaderHashes = Archive.GetShaderHashes();
			TMap<uint32, const TArray<int32>*> Hits;
			for (int32 Index = 0; Index < ShaderHashes.Num(); ++Index)
			{
				if (const TArray<int32>* ResultIndices = Wanted.Find(ShaderHashes[Index]))
				{
					Hits.Add(static_cast<uint32>(Index), ResultIndices);
					for (int32 ResultIndex : *ResultIndices)
					{
						Results[ResultIndex].Archives.AddUnique(Source.FilePath);
					}
				}
			}
			if (Hits.IsEmpty())
			{
				continue;
			}

#if WITH_EDITORONLY_DATA
			FString ArchiveName = FPaths::GetBaseFilename(Source.FilePath);
			if (ArchiveName.RemoveFromStart(TEXT("ShaderArchive-")))
			{
				const FString AssetInfoPath = FPaths::Combine(FPaths::GetPath(Source.FilePath),
					TEXT("ShaderAssetInfo-") + ArchiveName + TEXT(".assetinfo.json"));
				if (IFileManager::Get().FileExists(*AssetInfoPath) && !Archive.LoadAssetInfo(AssetInfoPath))
				{
					UE_LOGF(LogShaderHashResolver, Warning, "Cannot load shader asset info: %ls", *AssetInfoPath);
				}
			}
#endif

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

