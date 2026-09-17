// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace UE::GraphDsl
{
	struct FGraphDslDomainInfo;

	/**
	 * Validates a domain's vocabulary against the core grammar and checks its head and metadata
	 * lists for consistency. Domains are independent, so separate dialects may reuse words.
	 */
	GRAPHDSL_API bool ValidateDomainVocabulary(const FGraphDslDomainInfo& Info, FString& OutError);
}
