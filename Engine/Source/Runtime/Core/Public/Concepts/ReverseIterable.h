// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/StdBeginEnd.h"

namespace UE
{
	/**
	 * Concept which is satisfied if UE::RBegin and UE::REnd can be called on an lvalue of type T.
	 */
	template <typename T>
	concept CReverseIterable = requires(T&& Range)
	{
		UE::RBegin(Range);
		UE::REnd(Range);
	};
}
