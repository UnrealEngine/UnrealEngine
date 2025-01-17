// Copyright Epic Games, Inc. All Rights Reserved.

#include "DataValidationTestActor.h"

#include "Misc/DataValidation.h"

#define LOCTEXT_NAMESPACE "AssetValidation"

EDataValidationResult ADataValidationTestActor::IsDataValid(FDataValidationContext& Context) const 
{
    if (!bPassValidation)
    {
        Context.AddError(LOCTEXT("bPassValidationFalse", "bPassValidation is false"));
        return EDataValidationResult::Invalid;
    }
    return EDataValidationResult::Valid;
}

#undef LOCTEXT_NAMESPACE 