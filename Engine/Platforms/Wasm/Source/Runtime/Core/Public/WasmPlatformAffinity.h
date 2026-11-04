// Copyright Epic Games, Inc. All Rights Reserved.
// Browsers expose no thread affinity or priority; every mask is the generic one.

#pragma once

#include "GenericPlatform/GenericPlatformAffinity.h" // IWYU pragma: export

typedef FGenericPlatformAffinity FPlatformAffinityBase;
