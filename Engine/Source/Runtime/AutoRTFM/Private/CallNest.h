// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if UE_AUTORTFM

#include "AutoRTFM.h"
#include "LongJump.h"

#include <type_traits>

namespace AutoRTFM
{

class FContext;

class AUTORTFM_DISABLE FCallNest final
{
public:
	FCallNest(FCallNest* Parent, TransactionID Transaction) : Parent(Parent), Transaction(Transaction) {}

	FCallNest* const Parent;
	TransactionID const Transaction;
	FLongJump AbortJump;
	ETransactionStatus Status = ETransactionStatus::Executing;

	// Whether this succeeded or not is reflected in Context::GetStatus().
	template <typename TTryFunctor>
	ETransactionStatus Try(const TTryFunctor& TryFunctor);
};

// Call nests live on the stack of the function that pushes them, and are abandoned (without being
// destroyed) when a cascading abort or retry longjmps out of the frames that hold them.
static_assert(std::is_trivially_destructible_v<FCallNest>);

}  // namespace AutoRTFM

#endif  // UE_AUTORTFM
