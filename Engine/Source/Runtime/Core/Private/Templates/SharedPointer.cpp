// Copyright Epic Games, Inc. All Rights Reserved.

#include "Templates/SharedPointer.h"

#if DO_CHECK

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
void UE::Core::Private::OnNullSharedPtrDereference()
{
	FDebug::AssertFailed("IsValid()", __FILE__, __LINE__, PLATFORM_RETURN_ADDRESS(), TEXT("Attempting to dereference a null shared pointer."));
}

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
void UE::Core::Private::OnNullSharedPtrToSharedRef()
{
	FDebug::AssertFailed("IsValid()", __FILE__, __LINE__, PLATFORM_RETURN_ADDRESS(), TEXT("Attempting to create a shared reference from a null shared pointer. Shared references are never allowed to be null. Consider using TSharedPtr instead."));
}

#endif // DO_CHECK
