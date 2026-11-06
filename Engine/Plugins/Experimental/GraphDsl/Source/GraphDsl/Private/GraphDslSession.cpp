// Copyright Epic Games, Inc. All Rights Reserved.

#include "GraphDsl/GraphDslSession.h"

#include "Misc/SecureHash.h"

namespace UE::GraphDsl
{
	namespace
	{
		/** Number of leading hex characters of the SHA1 kept as the revision token. Ten characters
		 * (40 bits) is plenty to distinguish successive reads of one asset while staying short in the
		 * model's context. */
		constexpr int32 RevisionTokenLength = 10;
	}

	FString FGraphDslSessionManager::ComputeRevisionToken(const FString& Text)
	{
		FTCHARToUTF8 Utf8(*Text);

		FSHA1 Sha;
		Sha.Update(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
		const FSHAHash Hash = Sha.Finalize();

		const FString Full = Hash.ToString();
		return Full.Left(RevisionTokenLength).ToLower();
	}

	FString FGraphDslSessionManager::MakeKey(const FString& AssetPath, const FString& Scope)
	{
		// A NUL separator cannot appear in either part, so the key is unambiguous.
		return AssetPath + TEXT('\0') + Scope;
	}

	void FGraphDslSessionManager::Record(FGraphDslSession Session)
	{
		FString Key = MakeKey(Session.AssetPath, Session.Scope);
		Sessions.Add(MoveTemp(Key), MoveTemp(Session));
	}

	void FGraphDslSessionManager::Remove(const FString& AssetPath, const FString& Scope)
	{
		Sessions.Remove(MakeKey(AssetPath, Scope));
	}

	const FGraphDslSession* FGraphDslSessionManager::Find(const FString& AssetPath, const FString& Scope) const
	{
		return Sessions.Find(MakeKey(AssetPath, Scope));
	}

	void FGraphDslSessionManager::InvalidateAsset(const FString& AssetPath)
	{
		const FString Prefix = AssetPath + TEXT('\0');
		for (auto It = Sessions.CreateIterator(); It; ++It)
		{
			if (It.Key().StartsWith(Prefix, ESearchCase::CaseSensitive))
			{
				It.RemoveCurrent();
			}
		}
	}

	void FGraphDslSessionManager::Reset()
	{
		Sessions.Reset();
	}
}
