// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if UE_AUTORTFM

#include "CallNest.h"

namespace AutoRTFM
{

template <typename TTryFunctor>
ETransactionStatus FCallNest::Try(const TTryFunctor& TryFunctor)
{
	AbortJump.TryCatch(
		[&]()
		{
			TryFunctor();
			AUTORTFM_ASSERT(Status == ETransactionStatus::Executing);
		},
		[&]() { AUTORTFM_ASSERT(Status != ETransactionStatus::Executing); });
	return Status;
}

}  // namespace AutoRTFM

#endif  // #if UE_AUTORTFM
