// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
#include "VerseVM/VVMObject.h"
#include "VerseVM/Inline/VVMObjectInline.h"
#include "VerseVM/VVMCppClassInfo.h"
#include "VerseVM/VVMDebuggerVisitor.h"

namespace Verse
{
DEFINE_DERIVED_VCPPCLASSINFO(VObject);
DEFINE_TRIVIAL_VISIT_REFERENCES(VObject);

void VObject::VisitMembersImpl(FAllocationContext Context, FDebuggerVisitor& Visitor)
{
	Visitor.VisitObject([this, Context, &Visitor] {
		VEmergentType* EmergentType = GetEmergentType();
		for (auto It = EmergentType->Shape->CreateFieldsIterator(); It; ++It)
		{
			Visitor.Visit(LoadField(Context, *EmergentType, &It->Value), It->Key->AsStringView());
		}
	});
}
} // namespace Verse
#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)
