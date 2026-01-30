// Copyright Epic Games, Inc. All Rights Reserved.

#if defined(__AUTORTFM) && __AUTORTFM

#include "AutoRTFM.h"

#if AUTORTFM_SANITIZER

#include "StackRange.h"

namespace AutoRTFM::Sanitizer
{

AUTORTFM_DISABLE_NO_SANITIZE void Initialize();
AUTORTFM_DISABLE_NO_SANITIZE void Shutdown();

AUTORTFM_DISABLE_NO_SANITIZE size_t NumberOfIssuesFound();

AUTORTFM_DISABLE_NO_SANITIZE void StartTransaction(TransactionID ID, FStackRange StackRange);
AUTORTFM_DISABLE_NO_SANITIZE void CommitTransaction(TransactionID ID);
AUTORTFM_DISABLE_NO_SANITIZE void AbortTransaction(TransactionID ID);

AUTORTFM_DISABLE_NO_SANITIZE void ClosedWrite(TransactionID ID, void* Ptr, size_t Size, void* ProgramCounter);

}  // namespace AutoRTFM::Sanitizer

#endif  //  AUTORTFM_SANITIZER
#endif  // defined(__AUTORTFM) && __AUTORTFM
