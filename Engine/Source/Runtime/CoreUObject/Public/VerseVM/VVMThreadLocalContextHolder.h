// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "AutoRTFM/Defines.h"
#include "VVMLog.h"

namespace Verse
{
struct FContextImpl;

// For use by FContextImpl.
struct AUTORTFM_DISABLE FThreadLocalContextHolder
{
	FThreadLocalContextHolder() = default;
	COREUOBJECT_API ~FThreadLocalContextHolder();

	void Set(FContextImpl* InContext)
	{
		V_DIE_IF(Context);
		V_DIE_UNLESS(InContext);
		Context = InContext;
	}

	AUTORTFM_ENABLE FContextImpl* Get() const
	{
		return Context;
	}

private:
	FContextImpl* Context = nullptr;
};

} // namespace Verse
#endif // WITH_VERSE_VM
