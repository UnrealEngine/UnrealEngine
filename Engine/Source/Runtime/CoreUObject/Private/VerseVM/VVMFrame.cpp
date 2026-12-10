// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
#include "VerseVM/VVMFrame.h"
#include "Misc/StringBuilder.h"
#include "VerseVM/Inline/VVMCellInline.h"
#include "VerseVM/Inline/VVMMarkStackVisitorInline.h"
#include "VerseVM/VVMCppClassInfo.h"
#include "VerseVM/VVMLocation.h"
#include "VerseVM/VVMProcedure.h"
#include "VerseVM/VVMUniqueString.h"

namespace Verse
{

DEFINE_DERIVED_VCPPCLASSINFO(VHeapFrame);
TGlobalTrivialEmergentTypePtr<&VHeapFrame::StaticCppClassInfo> VHeapFrame::GlobalTrivialEmergentType;

template <typename TVisitor>
void VHeapFrame::VisitReferencesImpl(TVisitor& Visitor)
{
	VCell* CallerCell = static_cast<VHeapFrame*>(CallerFrame);
	Visitor.Visit(CallerCell, TEXT("CallerFrame"));
	Visitor.Visit(ReturnSlot, TEXT("ReturnSlot"));
	Visitor.Visit(Procedure, TEXT("Procedure"));
	Visitor.Visit(Registers, NumRegisters, TEXT("Registers"));
}

TGlobalHeapPtr<VHeapFrame> VHeapFrame::GlobalEmptyFrame;

void VHeapFrame::InitializeGlobals(FAllocationContext Context)
{
	VProcedure& EmptyProcedure = VProcedure::NewUninitialized(Context, 0, 0, 0, 0, 0, 0, 0, 0);
	EmptyProcedure.bNeedsHeapFrame = true;
	GlobalEmptyFrame.Set(Context, &VHeapFrame::New(Context, nullptr, nullptr, nullptr, EmptyProcedure));
}

} // namespace Verse
#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)
