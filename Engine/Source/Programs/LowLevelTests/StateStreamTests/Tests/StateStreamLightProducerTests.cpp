// Copyright Epic Games, Inc. All Rights Reserved.
#include "TestCommon/Initialization.h"
#include "TestHarness.h"
#include "TestMacros/Assertions.h"
#include "EntityStateStream.h"
#include "HAL/Thread.h"
#include "StateStreamConsumer.h"
#include "StateStreamManager.h"
#include "StateStreamProducer.h"
#include "StateStreamProxyAccess.h"
#include "StateStreamTestLane.h"

// The stream behaviours the renderer's light consumer (FLightSceneExtension) relies on:
// entities created and released from the engine's parallel game-thread work, and entities created and deleted
// within one consumer window still readable, so the consumer can free the proxy they carried.
namespace UE::StateStream
{
	struct FLightProducerTestEntity
	{
		static inline constexpr const TCHAR* DebugName = TEXT("LightProducerTestEntity");

		uint32 Marker = 0;
	};

	struct FLightProducerTestComponent
	{
		FLightProducerTestComponent() = default;
		explicit FLightProducerTestComponent(const float InValue) : Value(InValue)
		{
		}

		float Value = 0.0f;
	};

	FORCEINLINE void StateStreamInterpolate(const FStateStreamInterpolateContext& Context, FLightProducerTestComponent& Out,
		const FLightProducerTestComponent& From, const FLightProducerTestComponent& To)
	{
		StateStreamInterpolate(Context, Out.Value, From.Value, To.Value);
	}

	/** Binds nothing, like the renderer's walks of an entity type with no scene data: every walk is ungated. */
	class FLightProducerTestConsumer
	:	public FStateStreamConsumer
	,	public TEntityConsumerQueries<FLightProducerTestConsumer>
	{
	public:
		using FStateStreamConsumer::FStateStreamConsumer;
	};

	/** Records the side of the binding each walk asks its gate for, as a consumer binding entities to scene data reads it. */
	class FGateStateTestConsumer
	:	public FStateStreamConsumer
	,	public TEntityConsumerQueries<FGateStateTestConsumer>
	{
	public:
		using FStateStreamConsumer::FStateStreamConsumer;

		/** The gate TEntityConsumerQueries asks per entity: records DataState and admits every entity. */
		template<typename EntityType>
		bool IsQueryValid(const TEntityConsumerContext<EntityType>&, const EFilterDataState DataState) const
		{
			AskedStates.AddUnique(DataState);
			return true;
		}

		/** The states the walks asked since the last reset. */
		mutable TArray<EFilterDataState> AskedStates;
	};
}

TEST_CASE("StateStream::ParallelEntityCreateAndRelease", "[StateStream]")
{
	using namespace UE::StateStream;
	using FContext = TEntityConsumerContext<FLightProducerTestEntity>;

	TEntityStateStream<FLightProducerTestEntity>* StateStreamPtr = new TEntityStateStream<FLightProducerTestEntity>();
	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
	ManagerPtr->RegisterStateStream<FTestProducerType>(StateStreamPtr);
	FStateStreamProducer Producer(ManagerPtr, FTestProducerType());
	FLightProducerTestConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	Consumer.AddStateStream(StateStreamPtr);

	// End-of-frame render state creation runs on workers tagged EParallelGameThread, each creating entities through the world's producer.
	constexpr int32 NumWorkers = 4;
	constexpr int32 NumEntitiesPerWorker = 4096;
	constexpr int32 NumEntities = NumWorkers * NumEntitiesPerWorker;

	TArray<TStateStreamHandle<FLightProducerTestEntity>> Handles;
	Handles.SetNum(NumEntities);
	auto RunWorkers = [&Handles](const TFunction<void(int32 EntitySlot)>& Work)
	{
		TArray<TUniquePtr<FThread>> Workers;
		for (int32 WorkerIndex = 0; WorkerIndex < NumWorkers; ++WorkerIndex)
		{
			Workers.Add(MakeUnique<FThread>(TEXT("StateStreamParallelProducer"), [&Work, WorkerIndex]()
			{
				FTaskTagScope WorkerScope(ETaskTag::EParallelGameThread);
				for (int32 EntitySlot = WorkerIndex; EntitySlot < NumEntities; EntitySlot += NumWorkers)
				{
					Work(EntitySlot);
				}
			}));
		}
		for (TUniquePtr<FThread>& Worker : Workers)
		{
			Worker->Join();
		}
	};

	Producer.BeginProducerTick();
	RunWorkers([&Producer, &Handles](const int32 EntitySlot)
	{
		// Two id partitions, as different producer sources (light components, FastGeo) create entities in one stream.
		Producer.CreateEntityData(Handles[EntitySlot], FLightProducerTestEntity{ .Marker = uint32(EntitySlot) }, EntitySlot % 2);
		Handles[EntitySlot].SetComponentData(FLightProducerTestComponent(float(EntitySlot)));
	});
	Producer.EndProducerTick(100);

	// Catch2 assertions are not thread-safe, so everything is checked back on this thread.
	TSet<int32> EntityIndices;
	int32 NumInvalidHandles = 0;
	for (const TStateStreamHandle<FLightProducerTestEntity>& Handle : Handles)
	{
		NumInvalidHandles += Handle.IsHandleValid() ? 0 : 1;
		EntityIndices.Add(Handle.GetEntityIndex());
	}
	CHECK_EQUAL(NumInvalidHandles, 0);
	CHECK_EQUAL(EntityIndices.Num(), NumEntities);

	Consumer.BeginConsumerFrame(100);
	CHECK_EQUAL(Consumer.NumValidEntities<FLightProducerTestEntity>(), NumEntities);
	int32 NumCreated = 0;
	Consumer.ForeachCreatedEntities([&NumCreated](const FLightProducerTestEntity&, const FContext&)
	{
		++NumCreated;
	});
	CHECK_EQUAL(NumCreated, NumEntities);
	int32 NumWrongValues = 0;
	for (int32 EntitySlot = 0; EntitySlot < NumEntities; ++EntitySlot)
	{
		FLightProducerTestComponent Component;
		if (!Consumer.ExtractComponentData<FLightProducerTestEntity, FLightProducerTestComponent>(Handles[EntitySlot].GetEntityIndex(), Component)
			|| Component.Value != float(EntitySlot))
		{
			++NumWrongValues;
		}
	}
	CHECK_EQUAL(NumWrongValues, 0);
	Consumer.EndConsumerFrame();

	Producer.BeginProducerTick();
	RunWorkers([&Handles](const int32 EntitySlot)
	{
		Handles[EntitySlot].ReleaseEntityData();
	});
	Producer.EndProducerTick(200);

	Consumer.BeginConsumerFrame(200);
	int32 NumDeleted = 0;
	Consumer.ForeachDeletedEntities([&NumDeleted](const FLightProducerTestEntity&, const FContext&)
	{
		++NumDeleted;
	});
	CHECK_EQUAL(NumDeleted, NumEntities);
	Consumer.EndConsumerFrame();

	// The consumer lets the deleted entities go once it retires the tick that deleted them, and the producer frees them after.
	Producer.BeginProducerTick();
	Producer.EndProducerTick(300);
	Consumer.BeginConsumerFrame(300);
	Consumer.EndConsumerFrame();
	CHECK_EQUAL(Consumer.NumValidEntities<FLightProducerTestEntity>(), 0);
	Producer.BeginProducerTick();
	CHECK_EQUAL(GetProducerProxy(*StateStreamPtr).NumStoredEntities(), 0);
	Producer.EndProducerTick(400);

	Consumer.RemoveStateStream(StateStreamPtr);
}

TEST_CASE("StateStream::CreatedAndDeletedInOneWindowReadable", "[StateStream]")
{
	using namespace UE::StateStream;
	using FContext = TEntityConsumerContext<FLightProducerTestEntity>;

	TEntityStateStream<FLightProducerTestEntity>* StateStreamPtr = new TEntityStateStream<FLightProducerTestEntity>();
	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
	ManagerPtr->RegisterStateStream<FTestProducerType>(StateStreamPtr);
	FStateStreamProducer Producer(ManagerPtr, FTestProducerType());
	FLightProducerTestConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	Consumer.AddStateStream(StateStreamPtr);

	// A: created and released within one tick (a render state recreated within one frame).
	// B: created in one tick and released in the next, both before the consumer's next frame (the renderer skipped a frame).
	TStateStreamHandle<FLightProducerTestEntity> EntityA;
	TStateStreamHandle<FLightProducerTestEntity> EntityB;
	Producer.BeginProducerTick();
	Producer.CreateEntityData(EntityA, FLightProducerTestEntity{ .Marker = 1 });
	Producer.CreateEntityData(EntityB, FLightProducerTestEntity{ .Marker = 2 });
	EntityA.SetComponentData(FLightProducerTestComponent(7.0f));
	EntityB.SetComponentData(FLightProducerTestComponent(9.0f));
	const int32 IndexA = EntityA.GetEntityIndex();
	const int32 IndexB = EntityB.GetEntityIndex();
	EntityA.ReleaseEntityData();
	Producer.EndProducerTick(100);

	Producer.BeginProducerTick();
	EntityB.ReleaseEntityData();
	Producer.EndProducerTick(200);

	Consumer.BeginConsumerFrame(200);

	// What FLightSceneExtension::AllocateStreamLights does: a created entity already deleted is skipped, its proxy freed.
	TSet<int32> CreatedAndDeleted;
	Consumer.ForeachCreatedEntities([&CreatedAndDeleted](const FLightProducerTestEntity&, const FContext& Context)
	{
		if (Context.bIsDeleted)
		{
			CreatedAndDeleted.Add(Context.EntityIndex);
		}
	});
	CHECK(CreatedAndDeleted.Contains(IndexA));
	CHECK(CreatedAndDeleted.Contains(IndexB));

	FLightProducerTestComponent ComponentA;
	CHECK((Consumer.ExtractComponentData<FLightProducerTestEntity, FLightProducerTestComponent>(IndexA, ComponentA)));
	CHECK_EQUAL(ComponentA.Value, 7.0f);
	FLightProducerTestComponent ComponentB;
	CHECK((Consumer.ExtractComponentData<FLightProducerTestEntity, FLightProducerTestComponent>(IndexB, ComponentB)));
	CHECK_EQUAL(ComponentB.Value, 9.0f);

	// What FLightSceneExtension::UpdateInvisibleLights does: an ungated deleted walk reports them too.
	TSet<int32> Deleted;
	Consumer.ForeachDeletedEntities([&Deleted](const FLightProducerTestEntity&, const FContext& Context)
	{
		Deleted.Add(Context.EntityIndex);
	});
	CHECK(Deleted.Contains(IndexA));
	CHECK(Deleted.Contains(IndexB));

	Consumer.EndConsumerFrame();
	Consumer.RemoveStateStream(StateStreamPtr);
}

TEST_CASE("StateStream::CommandListsLastOneFrame", "[StateStream]")
{
	using namespace UE::StateStream;

	TEntityStateStream<FLightProducerTestEntity>* StateStreamPtr = new TEntityStateStream<FLightProducerTestEntity>();
	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
	ManagerPtr->RegisterStateStream<FTestProducerType>(StateStreamPtr);
	FStateStreamProducer Producer(ManagerPtr, FTestProducerType());
	FLightProducerTestConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	Consumer.AddStateStream(StateStreamPtr);

	auto GatherCreated = [&Consumer]()
	{
		TArray<int32> Visited;
		Consumer.ForeachCreatedCommands<FLightProducerTestEntity>([&Visited](const int32 EntityIndex) { Visited.Add(EntityIndex); });
		return Visited;
	};
	auto GatherDeleted = [&Consumer]()
	{
		TArray<int32> Visited;
		Consumer.ForeachDeletedCommands<FLightProducerTestEntity>([&Visited](const int32 EntityIndex) { Visited.Add(EntityIndex); });
		return Visited;
	};

	// What the scene's add does: the entity is written and its create command sent before the tick is sealed. The frame consuming the
	// creation checks the command against it, and its readers visit the command.
	TStateStreamHandle<FLightProducerTestEntity> Entity;
	Producer.BeginProducerTick();
	Producer.CreateEntityData(Entity, FLightProducerTestEntity{ .Marker = 1 });
	const int32 EntityIndex = Entity.GetEntityIndex();
	Consumer.EnqueueCreateCommand<FLightProducerTestEntity>(EntityIndex);
	Producer.EndProducerTick(100);

	Consumer.BeginConsumerFrame(100);
	CHECK(GatherCreated() == TArray<int32>{ EntityIndex });
	CHECK(GatherDeleted().IsEmpty());
	Consumer.EndConsumerFrame();

	// What the scene's remove does from the render thread: its command runs ahead of the tick holding the release. The next frame's readers
	// visit the command while the entity is still live, and no check expects its deletion yet.
	Consumer.EnqueueDeleteCommand<FLightProducerTestEntity>(EntityIndex);
	Producer.BeginProducerTick();
	Producer.EndProducerTick(200);

	Consumer.BeginConsumerFrame(200);
	CHECK(GatherCreated().IsEmpty());
	CHECK(GatherDeleted() == TArray<int32>{ EntityIndex });
	CHECK_EQUAL(Consumer.NumValidEntities<FLightProducerTestEntity>(), 1);
	Consumer.EndConsumerFrame();

	// The frame's end emptied both lists: the release reaches the frame after without a command.
	Producer.BeginProducerTick();
	Entity.ReleaseEntityData();
	Producer.EndProducerTick(300);

	Consumer.BeginConsumerFrame(300);
	CHECK(GatherCreated().IsEmpty());
	CHECK(GatherDeleted().IsEmpty());
	CHECK(Consumer.HasDeletedEntity<FLightProducerTestEntity>(EntityIndex));
	Consumer.EndConsumerFrame();

	// A frame that consumes no tick still empties the commands sent before it.
	Consumer.EnqueueDeleteCommand<FLightProducerTestEntity>(EntityIndex);
	Consumer.BeginConsumerFrame(300);
	CHECK(GatherDeleted() == TArray<int32>{ EntityIndex });
	Consumer.EndConsumerFrame();
	Consumer.BeginConsumerFrame(300);
	CHECK(GatherDeleted().IsEmpty());
	Consumer.EndConsumerFrame();

	Consumer.RemoveStateStream(StateStreamPtr);
}

TEST_CASE("StateStream::DeletedWalksAskDeletedGate", "[StateStream]")
{
	using namespace UE::StateStream;
	using FContext = TEntityConsumerContext<FLightProducerTestEntity>;
	using FIterator = TComponentIterator<FLightProducerTestEntity>;

	TEntityStateStream<FLightProducerTestEntity>* StateStreamPtr = new TEntityStateStream<FLightProducerTestEntity>();
	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
	ManagerPtr->RegisterStateStream<FTestProducerType>(StateStreamPtr);
	FStateStreamProducer Producer(ManagerPtr, FTestProducerType());
	FGateStateTestConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	Consumer.AddStateStream(StateStreamPtr);

	// A: in the scene, then released. B: created and released in one window. C: created.
	TStateStreamHandle<FLightProducerTestEntity> EntityA;
	TStateStreamHandle<FLightProducerTestEntity> EntityB;
	TStateStreamHandle<FLightProducerTestEntity> EntityC;
	Producer.BeginProducerTick();
	Producer.CreateEntityData(EntityA, FLightProducerTestEntity{ .Marker = 1 });
	EntityA.SetComponentData(FLightProducerTestComponent(1.0f));
	Producer.EndProducerTick(100);
	Consumer.BeginConsumerFrame(100);
	Consumer.EndConsumerFrame();

	Producer.BeginProducerTick();
	EntityA.ReleaseEntityData();
	Producer.CreateEntityData(EntityB, FLightProducerTestEntity{ .Marker = 2 });
	EntityB.SetComponentData(FLightProducerTestComponent(2.0f));
	EntityB.ReleaseEntityData();
	Producer.CreateEntityData(EntityC, FLightProducerTestEntity{ .Marker = 3 });
	EntityC.SetComponentData(FLightProducerTestComponent(3.0f));
	Producer.EndProducerTick(200);
	Consumer.BeginConsumerFrame(200);

	// The gate state each walk asks for: a walk of leaving entities admits them bound or not, a created one only unbound ones,
	// created and deleted ones included (never bound).
	auto AskedStates = [&Consumer](const auto& Walk)
	{
		Consumer.AskedStates.Reset();
		Walk();
		return Consumer.AskedStates;
	};
	const auto NoVisit = [](const FIterator&, const FContext&) {};
	CHECK(AskedStates([&] { Consumer.ForeachDeletedEntities([](const FLightProducerTestEntity&, const FContext&) {}); })
		== TArray<EFilterDataState>{ EFilterDataState::Deleted });
	CHECK(AskedStates([&] { Consumer.ForeachFilteredComponents(Filter::Deleted, NoVisit); })
		== TArray<EFilterDataState>{ EFilterDataState::Deleted });
	CHECK(AskedStates([&] { Consumer.ForeachFilteredComponents(Filter::Valid<FLightProducerTestComponent> && Filter::Deleted, NoVisit); })
		== TArray<EFilterDataState>{ EFilterDataState::Deleted });
	CHECK(AskedStates([&] { Consumer.ForeachFilteredComponents(Filter::Created && Filter::Deleted, NoVisit); })
		== TArray<EFilterDataState>{ EFilterDataState::Created });
	CHECK(AskedStates([&] { Consumer.ForeachFilteredComponents(Filter::Created && !Filter::Deleted, NoVisit); })
		== TArray<EFilterDataState>{ EFilterDataState::Created });
	CHECK(AskedStates([&] { Consumer.ForeachFilteredComponents(Filter::Valid<FLightProducerTestComponent>, NoVisit); })
		== TArray<EFilterDataState>{ EFilterDataState::Valid });
	Consumer.EndConsumerFrame();

	Producer.BeginProducerTick();
	EntityC.ReleaseEntityData();
	Producer.EndProducerTick(300);
	Consumer.RemoveStateStream(StateStreamPtr);
}
