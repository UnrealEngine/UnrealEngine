// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "ShaderSDCE.h"
#include "SDCE/SDCEContext.h"

namespace UE::ShaderMinifier::SDCE
{
	void MinifyInPlace(const TConstArrayView<FStringView>& DCESymbols, FString& Code)
	{
		FMemMark Mark(FMemStack::Get());
		FContext SDCEContext(DCESymbols);

		// Parse and extract semantics
		SDCEContext.Analyze(Code);

		// Minify in-place to the existing chunks
		SDCEContext.MinifyInPlace();
	}
	
	bool MinifyInPlace(const FShaderPreprocessOutput& PreprocessOutput, FString& Code)
	{
		// Get symbols to DCE
		TArray<FString, TInlineAllocator<32>> DCESymbols;
		PreprocessOutput.VisitDirectivesWithPrefix(ShaderMetadataPrefix,  [&DCESymbols](const FString* Value)
		{
			DCESymbols.Add(Value->RightChop(FCString::Strlen(ShaderMetadataPrefix)));
		});

		// Nothing to minify?
		if (DCESymbols.IsEmpty())
		{
			return false;
		}

		// To views
		TArray<FStringView, TInlineAllocator<32>> DCESymbolViews;
		for (const FParseStringType& Symbol : DCESymbols)
		{
			DCESymbolViews.Add(Symbol);
		}

		MinifyInPlace(DCESymbolViews, Code);
		return true;
	}
}
