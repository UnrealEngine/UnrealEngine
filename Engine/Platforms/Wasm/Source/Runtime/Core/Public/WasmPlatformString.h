// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "GenericPlatform/GenericWidePlatformString.h"

struct UE_DEPRECATED(5.7, "FWasmPlatformString has been deprecated, please use FPlatformString instead.") FWasmPlatformString
	: public FGenericWidePlatformString
{

};

typedef FGenericWidePlatformString FPlatformString;

// Format specifiers to be able to print values of these types correctly, for example when using UE_LOGF.
// SIZE_T format specifier
#define SIZE_T_FMT "lu"
// SIZE_T format specifier for lowercase hexadecimal output
#define SIZE_T_x_FMT "lx"
// SIZE_T format specifier for uppercase hexadecimal output
#define SIZE_T_X_FMT "lX"

// SSIZE_T format specifier
#define SSIZE_T_FMT "ld"
// SSIZE_T format specifier for lowercase hexadecimal output
#define SSIZE_T_x_FMT "lx"
// SSIZE_T format specifier for uppercase hexadecimal output
#define SSIZE_T_X_FMT "lX"

// PTRINT format specifier for decimal output
#define PTRINT_FMT "lld"
// PTRINT format specifier for lowercase hexadecimal output
#define PTRINT_x_FMT "llx"
// PTRINT format specifier for uppercase hexadecimal output
#define PTRINT_X_FMT "llX"

// UPTRINT format specifier for decimal output
#define UPTRINT_FMT "llu"
// UPTRINT format specifier for lowercase hexadecimal output
#define UPTRINT_x_FMT "llx"
// UPTRINT format specifier for uppercase hexadecimal output
#define UPTRINT_X_FMT "llX"

// int64 format specifier for decimal output
#define INT64_FMT "lld"
// int64 format specifier for lowercase hexadecimal output
#define INT64_x_FMT "llx"
// int64 format specifier for uppercase hexadecimal output
#define INT64_X_FMT "llX"

// uint64 format specifier for decimal output
#define UINT64_FMT "llu"
// uint64 format specifier for lowercase hexadecimal output
#define UINT64_x_FMT "llx"
// uint64 format specifier for uppercase hexadecimal output
#define UINT64_X_FMT "llX"
