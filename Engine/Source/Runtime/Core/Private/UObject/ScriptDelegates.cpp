// Copyright Epic Games, Inc. All Rights Reserved.

#include "UObject/ScriptDelegates.h"

#if UE_USE_DYNAMIC_DELEGATE_PAYLOADS

namespace UE::Core::Private
{
	std::atomic<const IDelegatePayloadCoreUObjectOps*>& GetDelegatePayloadCoreUObjectOps()
	{
		static std::atomic<const IDelegatePayloadCoreUObjectOps*> Result = nullptr;
		return Result;
	}
}

#endif
