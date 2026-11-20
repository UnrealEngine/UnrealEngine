// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace UE::GraphDsl
{
	struct FGraphDslDomainInfo;

	/**
	 * Validates a domain's vocabulary against the core grammar and checks its head and metadata
	 * lists for consistency. Dialects do not share a vocabulary, so any two dialects may reuse words,
	 * including a dialect and the one it derives from.
	 */
	GRAPHDSL_API bool ValidateDomainVocabulary(const FGraphDslDomainInfo& Info, FString& OutError);
}
