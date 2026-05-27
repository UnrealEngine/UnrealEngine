// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

class UEnum;

/*-----------------------------------------------------------------------------
C++ templated Static(Enum) retrieval function prototypes.
-----------------------------------------------------------------------------*/

// Note:
//
// If you get a 'call to deleted function' error when calling this, it likely means
// that you have called it with a forward-declared enum.
//
// To fix the issue, include the header with the UENUM declaration before calling
// this function.
template <typename EnumType> UEnum* StaticEnum() = delete;
