// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DragOpManager.h"

#include "Misc/AssertionMacros.h"
#include "Templates/UnrealTemplate.h"

namespace UE::CurveEditorTools
{
FScopedDragOp::FScopedDragOp(FDragOpManager& InManager)
	: Manager(&InManager)
{}

FScopedDragOp::FScopedDragOp(FScopedDragOp&& Other)
	: Manager(Other.Manager)
{
	Other.Manager = nullptr;
}

FScopedDragOp& FScopedDragOp::operator=(FScopedDragOp&& Other)
{
	if (this != &Other)
	{
		EndDragOp();
		Manager = Other.Manager;
		Other.Manager = nullptr;
	}
	return *this;
}

FScopedDragOp::~FScopedDragOp()
{
	EndDragOp();
}

FDragOpData& FScopedDragOp::Get() const
{
	check(Manager);
	return Manager->GetActiveDragOp();
}

void FScopedDragOp::EndDragOp()
{
	if (Manager)
	{
		Manager->ActiveDragOp.Reset();
		Manager = nullptr;
	}
}

TOptional<FScopedDragOp> FDragOpManager::StartDragOp(FDragOpData&& InDragOp)
{
	// Callers check IsDragOpActive first: the operation has already opened its transaction by now.
	if (!ensureMsgf(!ActiveDragOp, TEXT("A Lattice drag operation is already active")))
	{
		return {};
	}
	ActiveDragOp.Emplace(MoveTemp(InDragOp));
	return FScopedDragOp(*this);
}
}
