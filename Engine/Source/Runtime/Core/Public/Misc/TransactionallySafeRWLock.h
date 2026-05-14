// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AutoRTFM.h"
#include "HAL/Platform.h"

#if UE_AUTORTFM
#include "Async/RWSharedMutexAdapters.h"
#include "Async/TransactionallySafeSharedMutex.h"
#else
#include "HAL/CriticalSection.h"
#endif // UE_AUTORTFM


#if UE_AUTORTFM
using FTransactionallySafeRWLock = ::UE::TRWToSharedMutexAdapter<::UE::FTransactionallySafeSharedMutex>;
#else
using FTransactionallySafeRWLock = ::FRWLock;
#endif
