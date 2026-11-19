// Copyright Epic Games, Inc. All Rights Reserved.

// Compiles dictBuilder/fastcover.c in its own translation unit, because fastcover.c and cover.c both include cover.h, which has no
// include guard.

#if WITH_ZSTD_DICTIONARY_TRAINING
#include "ZstdLibBegin.h"

#include "dictBuilder/fastcover.c"

#include "ZstdLibEnd.h"
#endif
