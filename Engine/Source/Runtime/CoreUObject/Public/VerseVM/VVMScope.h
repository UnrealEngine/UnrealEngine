// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VVMClass.h"
#include "VVMGlobalTrivialEmergentTypePtr.h"
#include "VVMWriteBarrier.h"

namespace Verse
{
/// The lexical scope of a function.
struct AUTORTFM_DISABLE VScope : VCell
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VCell);
	COREUOBJECT_API static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> GlobalTrivialEmergentType;

	TWriteBarrier<VScope> ParentScope;

	// Variables free in this scope but not free in `ParentScope`.
	const uint32 NumCaptures;
	TWriteBarrier<VValue> Captures[];

	static VScope& New(FAllocationContext, VScope* ParentScope, uint32 NumCaptures);
	static VScope& New(FAllocationContext, VArchetype& Archetype);
	static VScope& NewUninitialized(FAllocationContext, uint32 NumCaptures);

	VScope& GetRootScope();

	static void SerializeLayout(FAllocationContext, VScope*& This, FStructuredArchiveVisitor&);
	void SerializeImpl(FAllocationContext, FStructuredArchiveVisitor&);

private:
	static size_t NumBytes(uint32 NumCaptures);

	VScope(FAllocationContext, VScope* ParentScope, uint32 NumCaptures);
};
} // namespace Verse
#endif // WITH_VERSE_VM
