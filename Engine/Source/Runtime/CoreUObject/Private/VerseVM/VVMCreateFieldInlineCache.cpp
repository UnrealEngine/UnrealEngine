// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
#include "VerseVM/VVMCreateFieldInlineCache.h"
#include "VerseVM/Inline/VVMAbstractVisitorInline.h"
#include "VerseVM/Inline/VVMCellInline.h"
#include "VerseVM/Inline/VVMMarkStackVisitorInline.h"
#include "VerseVM/Inline/VVMValueInline.h"
#include "VerseVM/VVMCppClassInfo.h"

namespace Verse
{

DEFINE_DERIVED_VCPPCLASSINFO(VCreateFieldCacheEntry);
TGlobalTrivialEmergentTypePtr<&VCreateFieldCacheEntry::StaticCppClassInfo> VCreateFieldCacheEntry::GlobalTrivialEmergentType;

// Emergent type references are weak.
// Census clears caches whose types are dead.
DEFINE_TRIVIAL_VISIT_REFERENCES(VCreateFieldCacheEntry);

} // namespace Verse
#endif // WITH_VERSE_VM
