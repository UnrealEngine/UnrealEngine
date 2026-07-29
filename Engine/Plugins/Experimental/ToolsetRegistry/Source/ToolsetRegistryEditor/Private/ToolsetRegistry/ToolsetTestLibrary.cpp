// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/ToolsetTestLibrary.h"

#include "Editor.h"
#include "Editor/Transactor.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ToolsetTestLibrary)

void UToolsetTestLibrary::ResetTransactionBuffer()
{
	if (!GEditor || !GEditor->Trans)
	{
		return;
	}
	GEditor->Trans->Reset(NSLOCTEXT("ToolsetTestLibrary", "ResetTransactionBuffer", "Reset transaction buffer"));
}
