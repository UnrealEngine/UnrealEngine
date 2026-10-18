// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/DelegateBase.h"
#include "GenericPlatform/GenericPlatformMisc.h"

// using "not checked" user policy (means race detection is disabled) because this delegate is stored in a TSparseArray and causes its reallocation
// from inside delegate's execution. This is incompatible with race detection that needs to access the delegate instance after its execution
using FTimerDelegate = TDelegate<void(), FNotThreadSafeNotCheckedDelegateUserPolicy>;
