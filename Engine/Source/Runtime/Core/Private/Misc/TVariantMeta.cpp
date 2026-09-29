// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/TVariantMeta.h"

#if DO_CHECK

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
void UE::Core::Private::OnInvalidVariantTypeIndex(SIZE_T TypeIndex)
{
	FDebug::AssertFailed("TypeIndex < TypeCount", __FILE__, __LINE__, PLATFORM_RETURN_ADDRESS(), TEXT("Invalid TVariant type index %zu."), TypeIndex);
}

#endif // DO_CHECK
