// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "MassEntityTestTypes.h"
#include "Mass/ArchetypeGroup.h"
#include "Mass/ArchetypeGroupCommands.h"
#include "Mass/CommandBuffer.h"

#define LOCTEXT_NAMESPACE "MassTest"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::Test::RelationCommands
{

struct FGroupEntities_Deferred : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		const FArchetypeGroupType GroupType = EntityManager->FindOrAddArchetypeGroupType(TEXT("TestGroup"));
		const FArchetypeGroupHandle GroupA(GroupType, 7);
		const FArchetypeGroupHandle GroupB(GroupType, 8);

		TArray<FMassEntityHandle> Entities;
		EntityManager->BatchCreateEntities(IntsArchetype, 3, Entities);

		auto PushAndFlush = [this](const FArchetypeGroupHandle GroupHandle, const FMassEntityHandle Entity)
			{
				TArray<FMassEntityHandle> Batch = { Entity };
				EntityManager->Defer().PushCommand<UE::Mass::Command::FGroupEntities>(GroupHandle, MoveTemp(Batch));
				EntityManager->FlushCommands();
			};

		// FMassEntityManager cycles NumCommandBuffers command buffers per flush, each with its own per-type FGroupEntities instance.
		// Round three reuses round one's instance (asserted below), pinning Reset actually clearing Groups between flushes.
		const FMassCommandBuffer* FirstRoundBuffer = &EntityManager->Defer();

		PushAndFlush(GroupA, Entities[0]);
		AITEST_EQUAL("Flushing executes the deferred grouping", EntityManager->GetGroupForEntity(Entities[0], GroupType), GroupA);

		PushAndFlush(GroupA, Entities[1]);
		AITEST_EQUAL("The second round groups through the other command buffer", EntityManager->GetGroupForEntity(Entities[1], GroupType), GroupA);

		const FMassCommandBuffer* ThirdRoundBuffer = &EntityManager->Defer();
		AITEST_TRUE("Rounds one and three share a command buffer, and with it one FGroupEntities instance", ThirdRoundBuffer == FirstRoundBuffer);

		// regroup the first entity directly, then push an unrelated batch under the same group handle on the instance round one
		// used, pinning that round one's Reset drops its Groups entry rather than letting it replay onto the round-three flush
		EntityManager->BatchGroupEntities(GroupB, MakeArrayView(&Entities[0], 1));
		PushAndFlush(GroupA, Entities[2]);

		AITEST_EQUAL("The third flush affects only entities added since the first round"
			, EntityManager->GetGroupForEntity(Entities[0], GroupType), GroupB);
		AITEST_EQUAL("The third flush executes the third deferred grouping", EntityManager->GetGroupForEntity(Entities[2], GroupType), GroupA);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FGroupEntities_Deferred, "System.Mass.Commands.GroupEntities.Deferred");

} // namespace UE::Mass::Test::RelationCommands

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE
