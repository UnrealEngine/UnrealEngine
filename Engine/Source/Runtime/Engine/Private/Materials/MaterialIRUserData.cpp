// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/MaterialIRUserData.h"

#if WITH_EDITOR

struct FMaterialIRUserData::FOwnedNode
{
	FOwnedNode* Next;
	void* Data;
	void (*Destructor)(void*);
};

FMaterialIRUserData::FMaterialIRUserData(FMemStackBase& InAllocator)
: Allocator(InAllocator)
{
}

FMaterialIRUserData::~FMaterialIRUserData()
{
	Empty();
}

void FMaterialIRUserData::Empty()
{
	Data.Empty();

	// Owned instances are destructed in reverse insertion order. The backing memory is owned
	// by the FMemStackBase and freed when it is flushed, separately from this destructor.
	for (FOwnedNode* Node = OwnedHead; Node != nullptr; Node = Node->Next)
	{
		Node->Destructor(Node->Data);
	}
	OwnedHead = nullptr;
}

void FMaterialIRUserData::DeferDestruct(void* InData, void (*InDestructor)(void*))
{
	FOwnedNode* Node = (FOwnedNode*)Allocator.Alloc(sizeof(FOwnedNode), alignof(FOwnedNode));
	Node->Data = InData;
	Node->Destructor = InDestructor;
	Node->Next = OwnedHead;
	OwnedHead = Node;
}

#endif // WITH_EDITOR
