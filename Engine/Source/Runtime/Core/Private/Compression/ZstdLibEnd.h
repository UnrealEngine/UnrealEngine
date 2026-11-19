// Copyright Epic Games, Inc. All Rights Reserved.

// HEADER_UNIT_SKIP - Included only by the C files that compile zstd

// Included last by the C files that compile zstd. Restores the warnings that ZstdLibBegin.h turns off.

#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
