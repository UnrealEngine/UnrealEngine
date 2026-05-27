// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseVM/VVMVerseSubobjectBase.h"

namespace UE::AccessSpecifier
{
FVerseAccessSpecifier GetOwningFieldAccessSpecifier(TNotNull<const UBaseVerseSubobject*> Subobject)
{
	return Subobject->VerseAccessibility;
}

void SetOwningFieldAccessSpecifier(TNotNull<UBaseVerseSubobject*> Subobject, const FVerseAccessSpecifier& InSpec)
{
	Subobject->VerseAccessibility = InSpec;
}
} // namespace UE::AccessSpecifier
