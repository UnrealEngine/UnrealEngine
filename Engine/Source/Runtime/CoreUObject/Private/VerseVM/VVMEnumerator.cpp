// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
#include "VerseVM/VVMEnumerator.h"
#include "Templates/TypeHash.h"
#include "VerseVM/Inline/VVMCellInline.h"
#include "VerseVM/VVMCppClassInfo.h"
#include "VerseVM/VVMEnumeration.h"
#include "VerseVM/VVMUniqueString.h"

namespace Verse
{

DEFINE_DERIVED_VCPPCLASSINFO(VEnumerator);
TGlobalTrivialEmergentTypePtr<&VEnumerator::StaticCppClassInfo> VEnumerator::GlobalTrivialEmergentType;

template <typename TVisitor>
inline void VEnumerator::VisitReferencesImpl(TVisitor& Visitor)
{
	Visitor.Visit(Enumeration, TEXT("Enumeration"));
	Visitor.Visit(Name, TEXT("Name"));
}

uint32 VEnumerator::GetTypeHashImpl()
{
	return PointerHash(this);
}

void VEnumerator::AppendToStringImpl(FUtf8StringBuilderBase& Builder, FAllocationContext Context, EValueStringFormat Format, uint32 RecursionDepth)
{
	GetEnumeration()->AppendQualifiedName(Builder);
	Builder << UTF8TEXT('.');
	Builder << GetName()->AsStringView();
}

} // namespace Verse
#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)
