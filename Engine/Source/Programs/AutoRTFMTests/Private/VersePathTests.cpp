// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AutoRTFM.h"
#include "AutoRTFM/Testing.h"
#include "Catch2Includes.h"
#include "Containers/StringView.h"
#include "Containers/Utf8String.h"
#include "Misc/StringBuilder.h"
#include "Misc/VersePath.h"

using UE::Core::FStrongVersePath;
using UE::Core::FWeakVersePath;

namespace
{
// A weak handle is fresh only while a strong handle references its record, so checking freshness catches both a leaked
// and a dropped reference. Each test makes its own paths so that nothing else keeps them fresh.
bool IsFresh(FWeakVersePath Weak)
{
	return FStrongVersePath(Weak).IsValidHandle();
}

bool IsSamePath(FUtf8StringView Actual, FUtf8StringView Expected)
{
	return Actual.Equals(Expected, ESearchCase::CaseSensitive);
}
}

TEST_CASE("VersePath.WeakQueries")
{
	const FStrongVersePath Path(UTF8TEXTVIEW("/autortfm@example.com/WeakQueries/(/autortfm@example.com/WeakQueriesNested:)Leaf"));
	REQUIRE(Path.IsValidHandle());
	const FWeakVersePath Weak = Path.ToWeak();

	FUtf8String String;
	TUtf8StringBuilder<16> Builder;
	FWeakVersePath Parent = UE::Core::InvalidVersePathHandle;
	FWeakVersePath Nested = UE::Core::InvalidVersePathHandle;
	FUtf8String ElementID;

	SECTION("With Commit")
	{
		AutoRTFM::Testing::Commit([Weak, &String, &Builder, &Parent, &Nested, &ElementID]
		{
			String = Weak.ToString();
			Weak.ToString(Builder);
			Parent = Weak.GetParent();
			Nested = Weak.GetNested();
			ElementID = FUtf8String(Weak.GetElementID());
		});

		REQUIRE(IsSamePath(String, UTF8TEXTVIEW("/autortfm@example.com/WeakQueries/(/autortfm@example.com/WeakQueriesNested:)Leaf")));
		REQUIRE(IsSamePath(Builder.ToView(), String));
		REQUIRE(IsSamePath(Parent.ToString(), UTF8TEXTVIEW("/autortfm@example.com/WeakQueries")));
		REQUIRE(IsSamePath(Nested.ToString(), UTF8TEXTVIEW("/autortfm@example.com/WeakQueriesNested")));
		REQUIRE(IsSamePath(ElementID, UTF8TEXTVIEW("Leaf")));
	}

	SECTION("With Abort")
	{
		AutoRTFM::Testing::Abort([Weak, &String, &Builder, &Parent, &Nested, &ElementID]
		{
			String = Weak.ToString();
			Weak.ToString(Builder);
			Parent = Weak.GetParent();
			Nested = Weak.GetNested();
			ElementID = FUtf8String(Weak.GetElementID());
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(String.IsEmpty());
		REQUIRE(Builder.Len() == 0);
		REQUIRE(!Parent.IsValidHandle());
		REQUIRE(!Nested.IsValidHandle());
		REQUIRE(ElementID.IsEmpty());
	}
}

TEST_CASE("VersePath.StrongCreatedInTransaction")
{
	SECTION("With Commit")
	{
		FStrongVersePath Path;
		AutoRTFM::Testing::Commit([&Path]
		{
			Path = FStrongVersePath(UTF8TEXTVIEW("/autortfm@example.com/CreatedCommit"));
		});

		REQUIRE(IsSamePath(Path.ToString(), UTF8TEXTVIEW("/autortfm@example.com/CreatedCommit")));
		const FWeakVersePath Weak = Path.ToWeak();
		Path.Reset();
		REQUIRE(!IsFresh(Weak));
	}

	SECTION("With Abort")
	{
		FStrongVersePath Path;
		FWeakVersePath Weak = UE::Core::InvalidVersePathHandle;
		AutoRTFM::Testing::Abort([&Path, &Weak]
		{
			Path = FStrongVersePath(UTF8TEXTVIEW("/autortfm@example.com/CreatedAbort"));
			// Written in the open so that it survives the abort.
			UE_AUTORTFM_OPEN
			{
				Weak = Path.ToWeak();
			};
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(!Path.IsValidHandle());
		REQUIRE(Weak.IsValidHandle());
		REQUIRE(!IsFresh(Weak));
	}
}

TEST_CASE("VersePath.StrongCopiedInTransaction")
{
	SECTION("Copy Constructor With Commit")
	{
		FStrongVersePath Original(UTF8TEXTVIEW("/autortfm@example.com/CopyCommit"));
		FUtf8String CopyString;
		AutoRTFM::Testing::Commit([&Original, &CopyString]
		{
			const FStrongVersePath Copy = Original;
			CopyString = Copy.ToString();
		});

		REQUIRE(IsSamePath(CopyString, UTF8TEXTVIEW("/autortfm@example.com/CopyCommit")));
		const FWeakVersePath Weak = Original.ToWeak();
		Original.Reset();
		REQUIRE(!IsFresh(Weak));
	}

	SECTION("Copy Constructor With Abort")
	{
		FStrongVersePath Original(UTF8TEXTVIEW("/autortfm@example.com/CopyAbort"));
		AutoRTFM::Testing::Abort([&Original]
		{
			const FStrongVersePath Copy = Original;
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(IsSamePath(Original.ToString(), UTF8TEXTVIEW("/autortfm@example.com/CopyAbort")));
		const FWeakVersePath Weak = Original.ToWeak();
		Original.Reset();
		REQUIRE(!IsFresh(Weak));
	}

	SECTION("Copy Assignment With Commit")
	{
		FStrongVersePath Original(UTF8TEXTVIEW("/autortfm@example.com/AssignCommit"));
		FStrongVersePath Replaced(UTF8TEXTVIEW("/autortfm@example.com/AssignCommitReplaced"));
		const FWeakVersePath ReplacedWeak = Replaced.ToWeak();
		AutoRTFM::Testing::Commit([&Original, &Replaced]
		{
			Replaced = Original;
		});

		REQUIRE(Replaced == Original);
		REQUIRE(!IsFresh(ReplacedWeak));
		const FWeakVersePath Weak = Original.ToWeak();
		Original.Reset();
		REQUIRE(IsFresh(Weak));
		Replaced.Reset();
		REQUIRE(!IsFresh(Weak));
	}

	SECTION("Copy Assignment With Abort")
	{
		FStrongVersePath Original(UTF8TEXTVIEW("/autortfm@example.com/AssignAbort"));
		FStrongVersePath Replaced(UTF8TEXTVIEW("/autortfm@example.com/AssignAbortReplaced"));
		const FWeakVersePath ReplacedWeak = Replaced.ToWeak();
		AutoRTFM::Testing::Abort([&Original, &Replaced]
		{
			Replaced = Original;
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(Replaced.ToWeak() == ReplacedWeak);
		const FWeakVersePath Weak = Original.ToWeak();
		Original.Reset();
		REQUIRE(!IsFresh(Weak));
		Replaced.Reset();
		REQUIRE(!IsFresh(ReplacedWeak));
	}

	SECTION("Nested Abort")
	{
		FStrongVersePath Original(UTF8TEXTVIEW("/autortfm@example.com/NestedAbort"));
		AutoRTFM::ETransactionResult InnerResult = AutoRTFM::ETransactionResult::Committed;
		AutoRTFM::Testing::Commit([&Original, &InnerResult]
		{
			InnerResult = AutoRTFM::Transact([&Original]
			{
				const FStrongVersePath Copy = Original;
				AutoRTFM::AbortTransaction();
			});
		});

		REQUIRE(InnerResult == AutoRTFM::ETransactionResult::AbortedByRequest);
		const FWeakVersePath Weak = Original.ToWeak();
		Original.Reset();
		REQUIRE(!IsFresh(Weak));
	}
}

TEST_CASE("VersePath.StrongReleasedInTransaction")
{
	SECTION("With Commit")
	{
		FStrongVersePath Path(UTF8TEXTVIEW("/autortfm@example.com/ReleaseCommit"));
		const FWeakVersePath Weak = Path.ToWeak();
		bool bFreshBeforeCommit = false;
		AutoRTFM::Testing::Commit([&Path, Weak, &bFreshBeforeCommit]
		{
			Path.Reset();
			bFreshBeforeCommit = IsFresh(Weak);
		});

		REQUIRE(!Path.IsValidHandle());
		REQUIRE(bFreshBeforeCommit);
		REQUIRE(!IsFresh(Weak));
	}

	SECTION("With Abort")
	{
		FStrongVersePath Path(UTF8TEXTVIEW("/autortfm@example.com/ReleaseAbort"));
		const FWeakVersePath Weak = Path.ToWeak();
		AutoRTFM::Testing::Abort([&Path]
		{
			Path.Reset();
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(Path.ToWeak() == Weak);
		REQUIRE(IsSamePath(Path.ToString(), UTF8TEXTVIEW("/autortfm@example.com/ReleaseAbort")));
		Path.Reset();
		REQUIRE(!IsFresh(Weak));
	}
}
