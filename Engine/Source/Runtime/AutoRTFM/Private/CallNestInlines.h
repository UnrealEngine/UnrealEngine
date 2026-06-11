// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if (defined(__epic_clang__) && __epic_clang__)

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

#endif  // (defined(__epic_clang__) && __epic_clang__)
