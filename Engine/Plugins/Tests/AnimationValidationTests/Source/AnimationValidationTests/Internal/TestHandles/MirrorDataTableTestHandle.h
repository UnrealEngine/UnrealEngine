// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Animation/MirrorDataTable.h"
#include "TestHandles/TestHandle.h"

class USkeleton;

namespace UE::AnimationValidation::Tests
{
	template<>
	struct TTestHandle<UMirrorDataTable> : TTestHandleBase<UMirrorDataTable>
	{
		using TTestHandleBase::TTestHandleBase;

		// A new table for the skeleton with the row struct the mirror table factory sets; without one the table errors as soon as the engine fills it
		ANIMATIONVALIDATIONTESTS_API TTestHandle(UMirrorDataTable* Table, USkeleton* Skeleton);
	};
	using FMirrorTableHandle = TTestHandle<UMirrorDataTable>;
}
