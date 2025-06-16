// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/MaterialIRModule.h"
#include "Materials/MaterialIR.h"
#include "Materials/MaterialIRTypes.h"

#if WITH_EDITOR

FMaterialIRModule::FMaterialIRModule()
{
}

FMaterialIRModule::~FMaterialIRModule()
{
	Empty();
}

void FMaterialIRModule::Empty()
{
	Allocator.Flush();
	FMemory::Memset(RootBlocks, 0, sizeof(RootBlocks));

	for (int32 i = 0; i < MIR::NumStages; ++i)
	{
		Outputs[i].Empty();
	}

	Values.Empty();

	// Reset module statistics.
	for (int i = 0; i < MIR::NumStages; ++i)
	{
		Statistics.ExternalInputUsedMask[i].Init(false, (int)MIR::EExternalInput::Count);
	}

	Statistics.NumVertexTexCoords = 0;
	Statistics.NumPixelTexCoords = 0;
}

FStringView FMaterialIRModule::InternString(FStringView InString)
{
	// Allocate the buffer to contain the string
	FStringView::ElementType* String = (FStringView::ElementType*)Allocator.PushBytes(InString.NumBytes() + sizeof(FStringView::ElementType), alignof(FStringView::ElementType));

	// Copy the string over to the interned location
	FMemory::Memcpy(String, InString.GetData(), InString.NumBytes());

	// Mark the null-character at the end
	String[InString.Len()] = 0;

	return { String, InString.Len() };
}

void FMaterialIRModule::AddError(UMaterialExpression* Expression, FString Message)
{
	Errors.Push({ Expression, MoveTemp(Message) });
}

#endif // #if WITH_EDITOR
