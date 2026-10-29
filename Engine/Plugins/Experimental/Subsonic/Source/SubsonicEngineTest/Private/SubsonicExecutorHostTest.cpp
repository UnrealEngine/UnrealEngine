// Copyright Epic Games, Inc. All Rights Reserved.

#include "Components/ActorTestSpawner.h"
#include "CQTest.h"
#include "Engine/EngineBaseTypes.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/PropertyBag.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicExecutor.h"
#include "SubsonicExecutorHost.h"
#include "SubsonicExecutorHostTestAction.h"
#include "SubsonicHandles.h"
#include "UObject/Package.h"


namespace UE::Subsonic::Test
{
	TArray<float>& FSubsonicExecutorHostTestAction::GetResolvedValues()
	{
		static TArray<float> ResolvedValues;
		return ResolvedValues;
	}

	void FSubsonicExecutorHostTestAction::Execute(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext) const
	{
		GetResolvedValues().Add(ResolveParameter<float>(InContext, GET_MEMBER_NAME_CHECKED(FSubsonicExecutorHostTestAction, Value)));
	}

	namespace ExecutorHostTestPrivate
	{
		const FName TestParameterName("TestValue");

		// Creates a transient collection with a single no-op event named PlayEventName.
		USubsonicEventCollection* CreateCollection()
		{
			USubsonicEventCollection* Collection = NewObject<USubsonicEventCollection>(GetTransientPackage());
			if (!Collection->GetMutableDefinition().AddEvent(Core::PlayEventName))
			{
				return nullptr;
			}

			return Collection;
		}
	} // namespace ExecutorHostTestPrivate

	TEST_CLASS_WITH_FLAGS(SubsonicExecutorHostTest, "Audio.Subsonic.Engine",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	{
		FActorTestSpawner Spawner;
		USubsonicEventCollection* Collection = nullptr;

		BEFORE_EACH()
		{
			Collection = ExecutorHostTestPrivate::CreateCollection();
			ASSERT_THAT(IsNotNull(Collection));
		}

		TEST_METHOD(ShouldRunExecutorSkipsDedicatedServersAndNonGameWorlds)
		{
			ASSERT_THAT(IsTrue(FExecutorHost::ShouldRunExecutor(true, NM_Standalone)));
			ASSERT_THAT(IsTrue(FExecutorHost::ShouldRunExecutor(true, NM_ListenServer)));
			ASSERT_THAT(IsTrue(FExecutorHost::ShouldRunExecutor(true, NM_Client)));
			ASSERT_THAT(IsFalse(FExecutorHost::ShouldRunExecutor(true, NM_DedicatedServer)));
			ASSERT_THAT(IsFalse(FExecutorHost::ShouldRunExecutor(false, NM_Standalone)));
		}

		TEST_METHOD(StartRunsAnExecutorInAGameWorldUntilStopped)
		{
			FExecutorHost Host;
			ASSERT_THAT(IsTrue(Host.Start(*GetTransientPackage(), Spawner.GetWorld(), *Collection)));
			ASSERT_THAT(IsNotNull(Host.GetExecutor()));

			Host.Stop();
			ASSERT_THAT(IsFalse(Host.IsRunning()));
			ASSERT_THAT(IsNull(Host.GetExecutor()));
		}

		TEST_METHOD(ExecuteRecordedEventsExecutesEachEventOnce)
		{
			FExecutorHost Host;
			ASSERT_THAT(IsTrue(Host.Start(*GetTransientPackage(), Spawner.GetWorld(), *Collection)));

			const FRecordedEvent Record[] = { { 1, Core::PlayEventName }, { 2, Core::PlayEventName } };
			ASSERT_THAT(AreEqual(2, Host.ExecuteRecordedEvents(MakeArrayView(Record))));
			ASSERT_THAT(AreEqual(0, Host.ExecuteRecordedEvents(MakeArrayView(Record))));

			const FRecordedEvent GrownRecord[] = { { 1, Core::PlayEventName }, { 2, Core::PlayEventName }, { 3, Core::PlayEventName } };
			ASSERT_THAT(AreEqual(1, Host.ExecuteRecordedEvents(MakeArrayView(GrownRecord))));
			ASSERT_THAT(IsTrue(Host.GetLastExecutedSequence() == TOptional<int64>(3)));
		}

		TEST_METHOD(SetLastExecutedSequenceSkipsEarlierEvents)
		{
			FExecutorHost Host;
			ASSERT_THAT(IsTrue(Host.Start(*GetTransientPackage(), Spawner.GetWorld(), *Collection)));

			Host.SetLastExecutedSequence(5);
			const FRecordedEvent Record[] = { { 4, Core::PlayEventName }, { 5, Core::PlayEventName }, { 6, Core::PlayEventName } };
			ASSERT_THAT(AreEqual(1, Host.ExecuteRecordedEvents(MakeArrayView(Record))));
			ASSERT_THAT(IsTrue(Host.GetLastExecutedSequence() == TOptional<int64>(6)));
		}

		TEST_METHOD(EventsRecordedWhileStoppedAreConsumedWithoutExecuting)
		{
			FExecutorHost Host;
			const FRecordedEvent Record[] = { { 1, Core::PlayEventName }, { 2, Core::PlayEventName } };
			ASSERT_THAT(AreEqual(0, Host.ExecuteRecordedEvents(MakeArrayView(Record))));
			ASSERT_THAT(IsTrue(Host.GetLastExecutedSequence() == TOptional<int64>(2)));

			ASSERT_THAT(IsTrue(Host.Start(*GetTransientPackage(), Spawner.GetWorld(), *Collection)));
			ASSERT_THAT(AreEqual(0, Host.ExecuteRecordedEvents(MakeArrayView(Record))));

			const FRecordedEvent GrownRecord[] = { { 1, Core::PlayEventName }, { 2, Core::PlayEventName }, { 3, Core::PlayEventName } };
			ASSERT_THAT(AreEqual(1, Host.ExecuteRecordedEvents(MakeArrayView(GrownRecord))));
		}

		TEST_METHOD(RecordedParametersOverrideTheActionsOwnValue)
		{
			using namespace ExecutorHostTestPrivate;

			FSubsonicExecutorHostTestAction TestAction;
			TestAction.Value = 1.0f;
			TestAction.AddPropertyBinding(TestParameterName, GET_MEMBER_NAME_CHECKED(FSubsonicExecutorHostTestAction, Value));

			const Core::FEventHandle EventHandle{ .Collection = Collection->GetHandle(), .EventName = Core::PlayEventName };
			Core::FSubsonicEventActionDefinition* ActionDefinition = Collection->GetMutableDefinition().AddAction(EventHandle);
			ASSERT_THAT(IsNotNull(ActionDefinition));
			ActionDefinition->SetAction(TInstancedStruct<Core::FSubsonicEventActionBase>::Make<FSubsonicExecutorHostTestAction>(TestAction));

			FExecutorHost Host;
			ASSERT_THAT(IsTrue(Host.Start(*GetTransientPackage(), Spawner.GetWorld(), *Collection)));

			FRecordedEvent WithParameters{ 1, Core::PlayEventName };
			FInstancedPropertyBag& Bag = WithParameters.Parameters.GetParameters();
			Bag.AddProperty(TestParameterName, EPropertyBagPropertyType::Float);
			Bag.SetValueFloat(TestParameterName, 2.0f);

			FSubsonicExecutorHostTestAction::GetResolvedValues().Reset();
			const FRecordedEvent Record[] = { WithParameters, { 2, Core::PlayEventName } };
			ASSERT_THAT(AreEqual(2, Host.ExecuteRecordedEvents(MakeArrayView(Record))));

			const TArray<float>& ResolvedValues = FSubsonicExecutorHostTestAction::GetResolvedValues();
			ASSERT_THAT(AreEqual(2, ResolvedValues.Num()));
			ASSERT_THAT(IsTrue(ResolvedValues[0] == 2.0f));
			ASSERT_THAT(IsTrue(ResolvedValues[1] == 1.0f));
		}

		TEST_METHOD(SequenceGapWarnsAndContinues)
		{
			FExecutorHost Host;
			ASSERT_THAT(IsTrue(Host.Start(*GetTransientPackage(), Spawner.GetWorld(), *Collection)));
			Host.SetLastExecutedSequence(1);

			TestRunner->AddExpectedMessagePlain(TEXT("were dropped before this host saw them"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
			const FRecordedEvent Record[] = { { 4, Core::PlayEventName } };
			ASSERT_THAT(AreEqual(1, Host.ExecuteRecordedEvents(MakeArrayView(Record))));
			ASSERT_THAT(IsTrue(Host.GetLastExecutedSequence() == TOptional<int64>(4)));
		}
	};
} // namespace UE::Subsonic::Test
