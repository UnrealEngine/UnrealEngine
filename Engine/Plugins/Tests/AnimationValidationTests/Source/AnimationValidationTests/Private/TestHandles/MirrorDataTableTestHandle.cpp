// Copyright Epic Games, Inc. All Rights Reserved.

#include "TestHandles/MirrorDataTableTestHandle.h"

#include "Animation/MirrorDataTable.h"
#include "Animation/Skeleton.h"

namespace UE::AnimationValidation::Tests
{
	TTestHandle<UMirrorDataTable>::TTestHandle(UMirrorDataTable* Table, USkeleton* Skeleton)
		: TTestHandleBase(Table)
	{
		Table->RowStruct = FMirrorTableRow::StaticStruct();
		Table->Skeleton = Skeleton;
	}
}
