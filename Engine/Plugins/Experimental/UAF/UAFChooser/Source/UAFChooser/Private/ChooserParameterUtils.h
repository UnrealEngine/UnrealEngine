// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

class FText;
class UScriptStruct;
struct FBindableOutputBase;
struct FChooserEvaluationContext;
struct FUAFAssetInstance;

namespace UE::UAF::Private
{

// Returns the first UAF asset instance in the chooser context's parameters, or null if there is none.
FUAFAssetInstance* GetFirstUAFAssetInstance(FChooserEvaluationContext& Context);

// Validates a bound output against Type, the FBindableOutput wrapper struct it is stored as.
bool OutputHasErrors(const FBindableOutputBase& Output, const UScriptStruct* Type, FText& Message);

// The output's destination variable and sub-property path, or with bContainer, the asset owning it.
FText OutputLabel(const FBindableOutputBase& Output, bool bContainer);

}
