// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Templates/SharedPointer.h"

class FStructOnScope;
class IStructureDetailsView;
class UScriptStruct;

namespace UE::TmvMediaEditor::Transcode
{
	/** Enumerate all the derived struct. */
	TArray<UScriptStruct*> GetAllDerivedStruct(const UScriptStruct* InBaseStruct);
	
	/** Helper function to create a struct detail view for transcode job details panel. */
	TSharedPtr<IStructureDetailsView> CreateStructureDetailView(const TSharedPtr<FStructOnScope>& InStructOnScope);
}
