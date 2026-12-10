// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
