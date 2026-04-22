// Copyright Epic Games, Inc. All Rights Reserved.

#include "Metadata/PCGMetadataContainerTypes.h"

#include "Elements/Metadata/PCGMetadataOpElementBase.h"

#define LOCTEXT_NAMESPACE "PCGMetadataContainerTypes"

PCG::FPCGArrayAccessorSetter::FPCGArrayAccessorSetter(const FPCGArrayAccessorSetter& Other)
{
	PCGType = Other.PCGType;
	ElementSize = Other.ElementSize;
	AlignmentSize = Other.AlignmentSize;
	ConstructFunc = Other.ConstructFunc;
	CopyFunc = Other.CopyFunc;
	DestructFunc = Other.DestructFunc;
	
	Other.CopyMemoryTo(OwnMemory);
	bOwnMemory = !OwnMemory.IsEmpty();
}

PCG::FPCGArrayAccessorSetter& PCG::FPCGArrayAccessorSetter::operator=(const FPCGArrayAccessorSetter& Other)
{
	if (this == &Other)
	{
		// Nothing to do
		return *this;
	}

	// Need to make sure our own memory is clean.
	Reset();
	
	PCGType = Other.PCGType;
	ElementSize = Other.ElementSize;
	AlignmentSize = Other.AlignmentSize;
	ConstructFunc = Other.ConstructFunc;
	CopyFunc = Other.CopyFunc;
	DestructFunc = Other.DestructFunc;
	
	Other.CopyMemoryTo(OwnMemory);
	bOwnMemory = !OwnMemory.IsEmpty();
	
	return *this;
}

PCG::FPCGArrayAccessorSetter::FPCGArrayAccessorSetter(FPCGArrayAccessorSetter&& Other)
{
	PCGType = Other.PCGType;
	ElementSize = Other.ElementSize;
	AlignmentSize = Other.AlignmentSize;
	ConstructFunc = Other.ConstructFunc;
	CopyFunc = Other.CopyFunc;
	DestructFunc = Other.DestructFunc;

	Other.MoveMemoryTo(OwnMemory);
	bOwnMemory = !OwnMemory.IsEmpty();
}

PCG::FPCGArrayAccessorSetter& PCG::FPCGArrayAccessorSetter::operator=(FPCGArrayAccessorSetter&& Other)
{
	if (this == &Other)
	{
		// Nothing to do
		return *this;
	}

	// Need to make sure our own memory is clean.
	Reset();
	
	PCGType = Other.PCGType;
	ElementSize = Other.ElementSize;
	AlignmentSize = Other.AlignmentSize;
	ConstructFunc = Other.ConstructFunc;
	CopyFunc = Other.CopyFunc;
	DestructFunc = Other.DestructFunc;

	Other.MoveMemoryTo(OwnMemory);
	bOwnMemory = !OwnMemory.IsEmpty();
	
	return *this;
}

PCG::FPCGArrayAccessorSetter::~FPCGArrayAccessorSetter()
{
	Reset();
}

void PCG::FPCGArrayAccessorSetter::Reset()
{
	if (bOwnMemory)
	{
		check(ElementSize > 0);
		if (DestructFunc)
		{
			DestructFunc(OwnMemory.GetData(), OwnMemory.Num());
		}
		
		OwnMemory.Empty(0, ElementSize, AlignmentSize);
	}
	
	bOwnMemory = false;
}

void* PCG::FPCGArrayAccessorSetter::GetOwnedMemoryPtr()
{
	return bOwnMemory ? OwnMemory.GetData() : nullptr;
}

bool PCG::FPCGArrayAccessorSetter::IsOwningMemory() const
{
	return bOwnMemory;
}

int16 PCG::FPCGArrayAccessorSetter::GetPCGType() const
{
	return PCGType;
}

void PCG::FPCGArrayAccessorSetter::MoveMemoryTo(FScriptArray& Other, const int16 InPCGType)
{
	if (PCGType != InPCGType)
	{
		PCGLog::LogErrorOnGraph(LOCTEXT("MismatchedTypes", "Try to move memory from the setter to another array of the wrong type."));
		return;
	}

	MoveMemoryTo(Other);
}

void PCG::FPCGArrayAccessorSetter::MoveMemoryTo(FScriptArray& Other)
{
	if (bOwnMemory)
	{
		check(ElementSize > 0 && AlignmentSize > 0);
		Other.MoveAssign(OwnMemory, ElementSize, AlignmentSize);
	}
	
	bOwnMemory = false;
}

void PCG::FPCGArrayAccessorSetter::CopyMemoryTo(FScriptArray& Other) const
{
	if (!bOwnMemory)
	{
		return;
	}
	
	check(ElementSize > 0 && AlignmentSize > 0);
	
	Other.Empty(OwnMemory.Num(), ElementSize, AlignmentSize);
	Other.Add(OwnMemory.Num(), ElementSize, AlignmentSize);
	if (ConstructFunc)
	{
		ConstructFunc(Other.GetData(), Other.Num());
	}
	
	if (CopyFunc)
	{
		CopyFunc(Other.GetData(), OwnMemory.GetData(), Other.Num());
	}
	else
	{
		FMemory::Memcpy(Other.GetData(), OwnMemory.GetData(), Other.Num() * ElementSize);
	}
}

void PCG::FPCGArrayAccessorSetter::SetupAndAllocate(int32 Count, const int16 InPCGType)
{
	Reset();
	
	if (InPCGType >= static_cast<int16>(EPCGMetadataTypes::Count))
	{
		return;
	}
	
	PCGType = InPCGType;
	ElementSize = PCG::Private::GetElementSize(InPCGType);
	AlignmentSize = PCG::Private::GetAlignmentSize(InPCGType);
	ConstructFunc = PCG::Private::GetConstructMemoryFunc(InPCGType);
	DestructFunc = PCG::Private::GetDestroyMemoryFunc(InPCGType);
	if (!PCG::Private::CanBeMemcpy(InPCGType))
	{
		CopyFunc = PCG::Private::GetConstructibleTransformFunc(InPCGType, InPCGType);
	}
	
	check(ElementSize > 0 && AlignmentSize > 0);
	
	OwnMemory.Add(Count, ElementSize, AlignmentSize);
	if (ConstructFunc)
	{
		ConstructFunc(OwnMemory.GetData(), OwnMemory.Num());
	}
	
	bOwnMemory = true;
}

#undef LOCTEXT_NAMESPACE
