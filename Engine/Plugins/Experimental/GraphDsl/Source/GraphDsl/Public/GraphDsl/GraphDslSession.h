// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GraphDsl/DslForm.h"

namespace UE::GraphDsl
{
	// Last canonical baseline for one asset and scope, used for revision and staleness checks.
	struct FGraphDslSession
	{
		// Session identity.
		FString AssetPath;
		FString Scope;

		// Canonical text used as the next Edit baseline.
		FString BaselineText;

		// Parsed BaselineText with node IDs and exact positions retained for diffing.
		TArray<FDslForm> AnnotatedForms;

		// True when BaselineText included positions.
		bool bPositionsInText = false;

		// Token the caller must supply to edit this baseline.
		FString RevisionToken;

		// Domain change counter at record time; zero when unavailable.
		uint64 DomainChangeCounter = 0;
	};

	// Per-(asset, scope) sessions. Any asset write invalidates every scope.
	class FGraphDslSessionManager
	{
	public:
		// Replaces the session for the same asset and scope.
		GRAPHDSL_API void Record(FGraphDslSession Session);

		// Returns the matching session, or null when none has been recorded.
		GRAPHDSL_API const FGraphDslSession* Find(const FString& AssetPath, const FString& Scope) const;

		// Removes the session for one asset and scope, if any.
		GRAPHDSL_API void Remove(const FString& AssetPath, const FString& Scope);

		// Invalidates every scope of the asset.
		GRAPHDSL_API void InvalidateAsset(const FString& AssetPath);

		// Removes all recorded sessions.
		GRAPHDSL_API void Reset();

		// Short SHA1 prefix of Text's UTF-8 bytes.
		GRAPHDSL_API static FString ComputeRevisionToken(const FString& Text);

	private:
		static FString MakeKey(const FString& AssetPath, const FString& Scope);

		TMap<FString, FGraphDslSession> Sessions;
	};
}
