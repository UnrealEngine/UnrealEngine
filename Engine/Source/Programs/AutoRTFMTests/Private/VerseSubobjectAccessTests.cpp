// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AutoRTFM.h"
#include "AutoRTFM/Testing.h"
#include "AutoRTFMTestVerseSubobject.h"
#include "Catch2Includes.h"
#include "Misc/ScopeExit.h"
#include "Misc/VersePath.h"
#include "UObject/UObjectGlobals.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"
#include "VerseVM/VVMVerseSubobjectBase.h"

using UE::Core::FStrongVersePath;
using UE::Core::FWeakVersePath;

namespace
{
// A weak handle is fresh only while a strong handle references its record, so freshness shows which paths the access cache
// holds. Each test makes its own paths so that nothing else keeps them fresh.
bool IsFresh(FWeakVersePath Weak)
{
	return FStrongVersePath(Weak).IsValidHandle();
}
}

TEST_CASE("VerseSubobjectAccess.RebuildInTransaction")
{
	const TCHAR* KeptScope = TEXT("/autortfm@example.com/VerseSubobjectAccess/RebuildKept");
	const TCHAR* ReplacementScope = TEXT("/autortfm@example.com/VerseSubobjectAccess/RebuildReplacement");

	FRuntimeVerseAccessSpecifier RuntimeAccess;
	RuntimeAccess.Rebuild(FVerseAccessSpecifier(EVerseAccessLevel::Scoped, { KeptScope }));
	// Once this strong handle goes away, only the cache references the scope.
	const FWeakVersePath KeptWeak = FStrongVersePath(KeptScope).ToWeak();
	REQUIRE(IsFresh(KeptWeak));

	FStrongVersePath Replacement(ReplacementScope);
	const FWeakVersePath ReplacementWeak = Replacement.ToWeak();

	SECTION("With Commit")
	{
		AutoRTFM::Testing::Commit([&RuntimeAccess, ReplacementScope]
		{
			RuntimeAccess.Rebuild(FVerseAccessSpecifier(EVerseAccessLevel::Scoped, { ReplacementScope }));
		});
		Replacement.Reset();

		REQUIRE(!IsFresh(KeptWeak));
		REQUIRE(IsFresh(ReplacementWeak));
	}

	SECTION("With Abort")
	{
		AutoRTFM::Testing::Abort([&RuntimeAccess, ReplacementScope]
		{
			RuntimeAccess.Rebuild(FVerseAccessSpecifier(EVerseAccessLevel::Scoped, { ReplacementScope }));
			AutoRTFM::AbortTransaction();
		});
		Replacement.Reset();

		REQUIRE(IsFresh(KeptWeak));
		REQUIRE(!IsFresh(ReplacementWeak));
	}
}

TEST_CASE("VerseSubobjectAccess.SetOwningFieldAccessSpecifierInTransaction")
{
	using UE::AccessSpecifier::GetOwningFieldAccessSpecifier;
	using UE::AccessSpecifier::SetOwningFieldAccessSpecifier;

	UAutoRTFMTestVerseSubobject* Subobject = NewObject<UAutoRTFMTestVerseSubobject>();
	ON_SCOPE_EXIT
	{
		// Drops the cached paths so they don't outlive the test until a GC.
		SetOwningFieldAccessSpecifier(Subobject, FVerseAccessSpecifier(EVerseAccessLevel::Public), UE::Core::InvalidVersePathHandle);
		Subobject->MarkAsGarbage();
	};

	FWeakVersePath KeptWeak = UE::Core::InvalidVersePathHandle;
	{
		// Once this strong handle goes away, only the subobject's cache references the class.
		const FStrongVersePath Kept(TEXT("/autortfm@example.com/VerseSubobjectAccess/kept_class"));
		KeptWeak = Kept.ToWeak();
		SetOwningFieldAccessSpecifier(Subobject, FVerseAccessSpecifier(EVerseAccessLevel::Public), KeptWeak);
	}
	REQUIRE(IsFresh(KeptWeak));

	FStrongVersePath Replacement(TEXT("/autortfm@example.com/VerseSubobjectAccess/replacement_class"));
	const FWeakVersePath ReplacementWeak = Replacement.ToWeak();

	SECTION("With Commit")
	{
		AutoRTFM::Testing::Commit([Subobject, ReplacementWeak]
		{
			SetOwningFieldAccessSpecifier(Subobject, FVerseAccessSpecifier(EVerseAccessLevel::EpicInternal), ReplacementWeak);
		});
		Replacement.Reset();

		REQUIRE(GetOwningFieldAccessSpecifier(Subobject).GetAccess() == TOptional<EVerseAccessLevel>(EVerseAccessLevel::EpicInternal));
		REQUIRE(!IsFresh(KeptWeak));
		REQUIRE(IsFresh(ReplacementWeak));
	}

	SECTION("With Abort")
	{
		AutoRTFM::Testing::Abort([Subobject, ReplacementWeak]
		{
			SetOwningFieldAccessSpecifier(Subobject, FVerseAccessSpecifier(EVerseAccessLevel::EpicInternal), ReplacementWeak);
			AutoRTFM::AbortTransaction();
		});
		Replacement.Reset();

		REQUIRE(GetOwningFieldAccessSpecifier(Subobject).GetAccess() == TOptional<EVerseAccessLevel>(EVerseAccessLevel::Public));
		REQUIRE(IsFresh(KeptWeak));
		REQUIRE(!IsFresh(ReplacementWeak));
	}
}
