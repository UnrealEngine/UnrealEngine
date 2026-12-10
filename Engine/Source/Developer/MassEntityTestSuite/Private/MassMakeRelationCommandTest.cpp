// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "MassEntityTestTypes.h"
#include "Mass/RelationCommands.h"
#include "Mass/Relations/ChildOf.h"
#include "Mass/TestableEnsures.h"

#define LOCTEXT_NAMESPACE "MassTest"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::Test::RelationCommands
{

struct FMakeRelation_EmptyInput : FEntityTestBase
{
	// exposes the protected containers so the test can observe what Add recorded
	struct FTestMakeRelation : FMassCommandMakeRelation<FMassChildOfRelation>
	{
		using FMassCommandMakeRelation<FMassChildOfRelation>::Parents;
		using FMassCommandMakeRelation<FMassChildOfRelation>::TargetEntities;
	};

	virtual bool InstantTest() override
	{
		TArray<FMassEntityHandle> Entities;
		EntityManager->BatchCreateEntities(IntsArchetype, 3, Entities);

		MASS_SCOPED_ENSURE_TEST("both sides are required", 2);

		FTestMakeRelation Command;
		Command.Add(MakeArrayView(Entities), TConstArrayView<FMassEntityHandle>());
		AITEST_FALSE("Adding children with no parents gets rejected", Command.HasWork());
		AITEST_EQUAL("A rejected batch records no children", Command.TargetEntities.Num(), 0);
		AITEST_EQUAL("A rejected batch records no parents", Command.Parents.Num(), 0);

		Command.Add(TConstArrayView<FMassEntityHandle>(), MakeArrayView(&Entities[0], 1));
		AITEST_FALSE("Adding parents with no children gets rejected", Command.HasWork());
		AITEST_EQUAL("A rejected batch records no parents", Command.Parents.Num(), 0);

		Command.Add(MakeArrayView(Entities), MakeArrayView(&Entities[0], 1));
		AITEST_TRUE("A valid multi-children single-parent batch gets accepted", Command.HasWork());
		AITEST_EQUAL("The single parent gets replicated to match the children count", Command.Parents.Num(), Entities.Num());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FMakeRelation_EmptyInput, "System.Mass.Commands.MakeRelation.EmptyInput");

} // namespace UE::Mass::Test::RelationCommands

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE
