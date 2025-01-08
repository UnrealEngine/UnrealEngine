// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/TextFilterExpressionEvaluator.h"

enum class SEQUENCER_API ESequencerTextFilterValueType : uint8
{
	String,
	Boolean,
	Integer
};

struct SEQUENCER_API FSequencerTextFilterKeyword
{
	FString Keyword;
	FText Description;
};

/** Extends the ITextFilterExpressionContext interface to add support for suggestions. */
class ISequencerTextFilterExpressionContext : public ITextFilterExpressionContext
{ 
public:
	//~ Begin ISequencerTextFilterExpressionContext

	SEQUENCER_API virtual TSet<FName> GetKeys() const = 0;

	SEQUENCER_API virtual ESequencerTextFilterValueType GetValueType() const = 0;
	SEQUENCER_API virtual TArray<FSequencerTextFilterKeyword> GetValueKeywords() const { return {}; }

	SEQUENCER_API virtual FText GetDescription() const = 0;
	SEQUENCER_API virtual FText GetCategory() const { return FText::GetEmpty(); }

	//~ End ISequencerTextFilterExpressionContext
};
