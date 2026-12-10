// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "Mass/Debugger.h"

#if WITH_MASSENTITY_DEBUG

#include "Mass/EntityHandle.h"

UE_DISABLE_OPTIMIZATION_SHIP

namespace FMassDebugEntityRangeTest
{

// The debug entity range is process-wide state, so every test puts back the range it found
struct FDebugEntityRangeTestBase : FAITestBase
{
	int32 SavedBegin = INDEX_NONE;
	int32 SavedEnd = INDEX_NONE;

	virtual bool SetUp() override
	{
		UE::Mass::Debug::GetDebugEntitiesRange(SavedBegin, SavedEnd);
		return FAITestBase::SetUp();
	}

	virtual void TearDown() override
	{
		UE::Mass::Debug::SetDebugEntityRange(SavedBegin, SavedEnd);
		FAITestBase::TearDown();
	}

	static bool IsDebugging(const int32 Index)
	{
		return UE::Mass::Debug::IsDebuggingEntity(FMassEntityHandle(Index, 1));
	}
};

struct FDebugEntityRange_Cleared : FDebugEntityRangeTestBase
{
	virtual bool InstantTest() override
	{
		using namespace UE::Mass::Debug;
		SetDebugEntityRange(INDEX_NONE, INDEX_NONE);

		int32 Begin = 0;
		int32 End = 0;
		AITEST_FALSE("A cleared range reports no debug entities", HasDebugEntities());
		AITEST_FALSE("A cleared range is not a single entity", IsDebuggingSingleEntity());
		AITEST_FALSE("A cleared range is not a valid range", GetDebugEntitiesRange(Begin, End));
		AITEST_EQUAL("A cleared range reports INDEX_NONE as Begin", Begin, static_cast<int32>(INDEX_NONE));
		AITEST_EQUAL("A cleared range reports INDEX_NONE as End", End, static_cast<int32>(INDEX_NONE));
		AITEST_FALSE("A cleared range debugs no entity", IsDebugging(0));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FDebugEntityRange_Cleared, "System.Mass.Debug.EntityRangeState.Cleared");

struct FDebugEntityRange_Range : FDebugEntityRangeTestBase
{
	virtual bool InstantTest() override
	{
		using namespace UE::Mass::Debug;
		SetDebugEntityRange(3, 7);

		int32 Begin = INDEX_NONE;
		int32 End = INDEX_NONE;
		AITEST_TRUE("A set range reports debug entities", HasDebugEntities());
		AITEST_FALSE("A range of several indices is not a single entity", IsDebuggingSingleEntity());
		AITEST_TRUE("A set range is a valid range", GetDebugEntitiesRange(Begin, End));
		AITEST_EQUAL("GetDebugEntitiesRange returns the Begin that was set", Begin, 3);
		AITEST_EQUAL("GetDebugEntitiesRange returns the End that was set", End, 7);
		AITEST_FALSE("The index below Begin is not debugged", IsDebugging(2));
		AITEST_TRUE("Begin is debugged", IsDebugging(3));
		AITEST_TRUE("An index inside the range is debugged", IsDebugging(5));
		AITEST_TRUE("End is debugged", IsDebugging(7));
		AITEST_FALSE("The index above End is not debugged", IsDebugging(8));

		FColor Color = FColor::Transparent;
		const FMassEntityHandle Entity(5, 1);
		AITEST_TRUE("A debugged entity reports true with a color out parameter", IsDebuggingEntity(Entity, &Color));
		AITEST_EQUAL("A debugged entity gets its debug color", Color, GetEntityDebugColor(Entity));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FDebugEntityRange_Range, "System.Mass.Debug.EntityRangeState.Range");

struct FDebugEntityRange_SingleEntity : FDebugEntityRangeTestBase
{
	virtual bool InstantTest() override
	{
		using namespace UE::Mass::Debug;
		SetDebugEntityRange(5, 5);

		AITEST_TRUE("Begin equal to End is a single entity", IsDebuggingSingleEntity());
		AITEST_TRUE("The single entity is debugged", IsDebugging(5));
		AITEST_FALSE("Its neighbour below is not debugged", IsDebugging(4));
		AITEST_FALSE("Its neighbour above is not debugged", IsDebugging(6));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FDebugEntityRange_SingleEntity, "System.Mass.Debug.EntityRangeState.SingleEntity");

struct FDebugEntityRange_Inverted : FDebugEntityRangeTestBase
{
	virtual bool InstantTest() override
	{
		using namespace UE::Mass::Debug;
		SetDebugEntityRange(7, 3);

		int32 Begin = INDEX_NONE;
		int32 End = INDEX_NONE;
		AITEST_TRUE("An inverted range still reports debug entities", HasDebugEntities());
		AITEST_FALSE("An inverted range is not a valid range", GetDebugEntitiesRange(Begin, End));
		AITEST_EQUAL("An inverted range reports its Begin", Begin, 7);
		AITEST_EQUAL("An inverted range reports its End", End, 3);
		AITEST_FALSE("An inverted range debugs no entity", IsDebugging(5));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FDebugEntityRange_Inverted, "System.Mass.Debug.EntityRangeState.Inverted");

// Begin and End share one 64-bit value: a negative End must not bleed into Begin and the halves must not swap
struct FDebugEntityRange_BoundsKeptApart : FDebugEntityRangeTestBase
{
	virtual bool InstantTest() override
	{
		using namespace UE::Mass::Debug;
		int32 Begin = 0;
		int32 End = 0;

		SetDebugEntityRange(5, INDEX_NONE);
		AITEST_FALSE("A range with End INDEX_NONE reports no debug entities", HasDebugEntities());
		GetDebugEntitiesRange(Begin, End);
		AITEST_EQUAL("Begin survives an INDEX_NONE End", Begin, 5);
		AITEST_EQUAL("End INDEX_NONE survives", End, static_cast<int32>(INDEX_NONE));

		SetDebugEntityRange(INDEX_NONE, 5);
		AITEST_FALSE("A range with Begin INDEX_NONE reports no debug entities", HasDebugEntities());
		AITEST_FALSE("A range with Begin INDEX_NONE is not a single entity", IsDebuggingSingleEntity());
		GetDebugEntitiesRange(Begin, End);
		AITEST_EQUAL("Begin INDEX_NONE survives", Begin, static_cast<int32>(INDEX_NONE));
		AITEST_EQUAL("End survives an INDEX_NONE Begin", End, 5);

		SetDebugEntityRange(0, MAX_int32);
		AITEST_TRUE("A range ending at MAX_int32 is a valid range", GetDebugEntitiesRange(Begin, End));
		AITEST_EQUAL("Begin 0 survives End MAX_int32", Begin, 0);
		AITEST_EQUAL("End MAX_int32 survives", End, MAX_int32);
		AITEST_TRUE("Index 0 is in the range", IsDebugging(0));
		AITEST_TRUE("Index MAX_int32 is in the range", IsDebugging(MAX_int32));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FDebugEntityRange_BoundsKeptApart, "System.Mass.Debug.EntityRangeState.BoundsKeptApart");

} // namespace FMassDebugEntityRangeTest

UE_ENABLE_OPTIMIZATION_SHIP

#endif // WITH_MASSENTITY_DEBUG
