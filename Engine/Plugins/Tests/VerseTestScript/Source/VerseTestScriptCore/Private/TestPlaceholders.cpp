// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_VERSE_VM

#include "AutoRTFM.h"
#include "VerseTestScriptCore.gen.h"
#include "VerseValue.h"
#include "VerseVM/Inline/VVMValueInline.h"
#include "VerseVM/VVMContext.h"
#include "VerseVM/VVMPlaceholder.h"

namespace
{
// VPlaceholder is not instrumented, so it cannot be constructed from the closed code a native body runs in. An abort
// leaves the cell unreachable, which the GC handles.
AUTORTFM_OPEN Verse::VValue NewUnboundPlaceholder()
{
    Verse::FAllocationContext Context = Verse::FAllocationContextPromise{};
    return Verse::VValue::Placeholder(Verse::VPlaceholder::New(Context, 0));
}
} // namespace

namespace verse::VerseTestScriptCmd
{
FVerseValue MakePlaceholder(verse::type)
{
    return FVerseValue(NewUnboundPlaceholder());
}
} // namespace verse::VerseTestScriptCmd

#endif // WITH_VERSE_VM
