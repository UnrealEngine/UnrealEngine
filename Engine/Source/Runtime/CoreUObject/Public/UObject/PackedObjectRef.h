// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "UObject/ObjectHandleDefines.h"

#if UE_WITH_OBJECT_HANDLE_LATE_RESOLVE

namespace UE::CoreUObject::Private
{
	/**
	 * FPackedObjectRef represents a lightweight reference that can fit in the space of a pointer and be able to refer to an object
	 * (or null) that may or may not be loaded without pointing to its location in memory (even if it is currently loaded).
	 */
	struct FPackedObjectRef
	{
		[[nodiscard]] FPackedObjectRef() = default;

		[[nodiscard]] explicit FPackedObjectRef(UPTRINT InEncodedRef)
			: EncodedRef(InEncodedRef)
		{
		}

		// Must be 0 for a reference to null.
		// The least significant bit must always be 1 in a non-null reference.
		UPTRINT EncodedRef;

		inline bool operator==(FPackedObjectRef RHS) const
		{
			return EncodedRef == RHS.EncodedRef;
		}

		inline bool operator!=(FPackedObjectRef RHS) const
		{
			return EncodedRef != RHS.EncodedRef;
		}

		friend inline uint32 GetTypeHash(FPackedObjectRef ObjectRef)
		{
			return InternalGetTypeHashHelper(ObjectRef);
		}

		inline bool IsNull() { return EncodedRef == 0; }

	private:
		COREUOBJECT_API static uint32 InternalGetTypeHashHelper(FPackedObjectRef ObjectRef);
	};
}

#endif
