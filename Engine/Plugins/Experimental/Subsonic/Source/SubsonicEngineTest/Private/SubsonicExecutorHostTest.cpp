// Copyright Epic Games, Inc. All Rights Reserved.

#include "Components/ActorTestSpawner.h"
#include "CQTest.h"
#include "Engine/EngineBaseTypes.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/PropertyBag.h"
#include "SubsonicBindingUtils.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicExecutor.h"
#include "SubsonicExecutorHost.h"
#include "SubsonicExecutorHostTestAction.h"
#include "SubsonicHandles.h"
#include "SubsonicParameterStore.h"
#include "SubsonicValidation.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "UObject/Package.h"
#include "UObject/ScriptInterface.h"
#include "UObject/UnrealType.h"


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

		// No public API authors event-own parameters, so reach the Parameters member by reflection.
		FSubsonicParameterStore& GetEventParameters(Core::FSubsonicEvent& Event)
		{
			const FStructProperty* ParametersProperty = CastField<FStructProperty>(
				Core::FSubsonicEvent::StaticStruct()->FindPropertyByName(Core::FSubsonicEvent::GetParametersPropertyName()));
			check(ParametersProperty != nullptr);
			return *ParametersProperty->ContainerPtrToValuePtr<FSubsonicParameterStore>(&Event);
		}

		void AddFloat(FSubsonicParameterStore& Store, FName Name, float Value, ESubsonicMemberAccess Access)
		{
			Store.GetParameters().AddProperty(Name, EPropertyBagPropertyType::Float);
			Store.GetParameters().SetValueFloat(Name, Value);
			Store.SetMemberAccess(Name, Access);
		}

		void AddObject(FSubsonicParameterStore& Store, FName Name, ESubsonicMemberAccess Access)
		{
			Store.GetParameters().AddProperty(Name, EPropertyBagPropertyType::Object, UObject::StaticClass());
			Store.SetMemberAccess(Name, Access);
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

		TEST_METHOD(ValidationWarnsOfAPrivateParameterAPublicOneOfItsNameReplaces)
		{
			using namespace ExecutorHostTestPrivate;

			// A parent's public Level, which the collection overrides with a private one, and the collection's public
			// Gain, which the event's own private Gain shares a name with: a public one replaces each. The collection's
			// private Pitch over the parent's public Pitch of another type, and the event's private Pan, which only an
			// executor write can reach, are the constants their bindings play.
			USubsonicEventCollection* Parent = NewObject<USubsonicEventCollection>(GetTransientPackage());
			FSubsonicParameterStore& ParentParameters = Parent->GetMutableDefinition().GetMutableParameters();
			AddFloat(ParentParameters, "Level", 3.0f, ESubsonicMemberAccess::Public);
			AddObject(ParentParameters, "Pitch", ESubsonicMemberAccess::Public);

			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			Definition.AddReferencedCollection(TScriptInterface<Core::ISubsonicEventCollectionCore>(Parent));
			AddFloat(Definition.GetMutableParameters(), "Level", 5.0f, ESubsonicMemberAccess::Private);
			AddFloat(Definition.GetMutableParameters(), "Gain", 2.0f, ESubsonicMemberAccess::Public);
			AddFloat(Definition.GetMutableParameters(), "Pitch", 6.0f, ESubsonicMemberAccess::Private);

			const Core::FEventHandle EventHandle{ .Collection = Collection->GetHandle(), .EventName = Core::PlayEventName };
			Core::FSubsonicEvent* Event = Definition.FindMutableEvent(EventHandle);
			ASSERT_THAT(IsNotNull(Event));
			CA_ASSUME(Event);
			FSubsonicParameterStore& EventParameters = GetEventParameters(*Event);
			AddFloat(EventParameters, "Gain", 7.0f, ESubsonicMemberAccess::Private);
			AddFloat(EventParameters, "Pan", 4.0f, ESubsonicMemberAccess::Private);

			// The warnings of a private parameter a public one replaces, sorted and comma-joined as "<Event>.<Parameter>",
			// the event part empty for a collection parameter.
			const auto FindOverriddenParameters = [&Definition]()
			{
				TArray<Core::Validation::FSubsonicDataValidationContext> Findings;
				Core::Validation::ValidateDefinition(Definition, { }, Findings);

				TArray<FString> Overridden;
				for (const Core::Validation::FSubsonicDataValidationContext& Finding : Findings)
				{
					if (Finding.ProducerId == FName("PrivateParameterOverridden") && Finding.Severity == Core::Validation::ESeverity::Warning)
					{
						Overridden.Add(FString::Printf(TEXT("%s.%s"), Finding.EventName.IsNone() ? TEXT("") : *Finding.EventName.ToString(), *Finding.ParameterName.ToString()));
					}
				}
				Overridden.Sort();
				return FString::Join(Overridden, TEXT(","));
			};

			ASSERT_THAT(AreEqual(FString::Printf(TEXT(".Level,%s.Gain"), *Core::PlayEventName.ToString()), FindOverriddenParameters()));

			// Made public, each override plays, and nothing warns.
			Definition.GetMutableParameters().SetMemberAccess("Level", ESubsonicMemberAccess::Public);
			EventParameters.SetMemberAccess("Gain", ESubsonicMemberAccess::Public);
			ASSERT_THAT(AreEqual(FString(), FindOverriddenParameters()));
		}

		TEST_METHOD(ABindingPlaysTheSameValueInTheEditorAsInItsCollectionCooked)
		{
			using namespace ExecutorHostTestPrivate;

			// A parent's public Level, which the collection overrides with a private one; the collection's public Gain,
			// which the event's own private Gain shares a name with; the event's private Pan, which an executor write of
			// its name can reach; the collection's private Pitch, which overrides the parent's public Pitch of another
			// type; and the event's private Rate under the collection's public Rate of another type, which overrides the
			// parent's public Rate of the event's type.
			USubsonicEventCollection* Parent = NewObject<USubsonicEventCollection>(GetTransientPackage());
			FSubsonicParameterStore& ParentParameters = Parent->GetMutableDefinition().GetMutableParameters();
			AddFloat(ParentParameters, "Level", 3.0f, ESubsonicMemberAccess::Public);
			AddObject(ParentParameters, "Pitch", ESubsonicMemberAccess::Public);
			AddFloat(ParentParameters, "Rate", 8.0f, ESubsonicMemberAccess::Public);

			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			Definition.AddReferencedCollection(TScriptInterface<Core::ISubsonicEventCollectionCore>(Parent));
			AddFloat(Definition.GetMutableParameters(), "Level", 5.0f, ESubsonicMemberAccess::Private);
			AddFloat(Definition.GetMutableParameters(), "Gain", 2.0f, ESubsonicMemberAccess::Public);
			AddFloat(Definition.GetMutableParameters(), "Pitch", 6.0f, ESubsonicMemberAccess::Private);
			AddObject(Definition.GetMutableParameters(), "Rate", ESubsonicMemberAccess::Public);

			const Core::FEventHandle EventHandle{ .Collection = Collection->GetHandle(), .EventName = Core::PlayEventName };
			Core::FSubsonicEvent* Event = Definition.FindMutableEvent(EventHandle);
			ASSERT_THAT(IsNotNull(Event));
			CA_ASSUME(Event);
			FSubsonicParameterStore& EventParameters = GetEventParameters(*Event);
			AddFloat(EventParameters, "Gain", 7.0f, ESubsonicMemberAccess::Private);
			AddFloat(EventParameters, "Pan", 4.0f, ESubsonicMemberAccess::Private);
			AddFloat(EventParameters, "Rate", 1.0f, ESubsonicMemberAccess::Private);

			// An action bound to each, seeded as the editor seeds them.
			const FName ParameterNames[] = { "Level", "Gain", "Pan", "Pitch", "Rate" };
			for (const FName ParameterName : ParameterNames)
			{
				FSubsonicExecutorHostTestAction TestAction;
				TestAction.AddPropertyBinding(ParameterName, GET_MEMBER_NAME_CHECKED(FSubsonicExecutorHostTestAction, Value));
				Core::FSubsonicEventActionDefinition* ActionDefinition = Definition.AddAction(EventHandle);
				ASSERT_THAT(IsNotNull(ActionDefinition));
				CA_ASSUME(ActionDefinition);
				ActionDefinition->SetAction(TInstancedStruct<Core::FSubsonicEventActionBase>::Make<FSubsonicExecutorHostTestAction>(TestAction));
			}
			Definition.BindAllParameters();

			// The tooling names the parameter that plays: the parent's Level, and the private constants of Pitch and Rate.
			const FProperty* ValueProperty = FSubsonicExecutorHostTestAction::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FSubsonicExecutorHostTestAction, Value));
			ASSERT_THAT(IsNotNull(ValueProperty));
			CA_ASSUME(ValueProperty);
			ASSERT_THAT(IsTrue(Core::BindingUtils::FindBindingSource(Definition, Event, "Level", *ValueProperty).Store == &ParentParameters));
			ASSERT_THAT(IsTrue(Core::BindingUtils::FindBindingSource(Definition, Event, "Pitch", *ValueProperty).Store == &Definition.GetParameters()));
			ASSERT_THAT(IsTrue(Core::BindingUtils::FindBindingSource(Definition, Event, "Rate", *ValueProperty).Store == &EventParameters));

			// Every authored value changes after seeding, so a value a play reads tells itself apart from the constant
			// seeding copied in.
			for (FSubsonicParameterStore* Store : { &ParentParameters, &Definition.GetMutableParameters(), &EventParameters })
			{
				for (const FName ParameterName : ParameterNames)
				{
					if (const TValueOrError<float, EPropertyBagResult> Value = Store->GetParameters().GetValueFloat(ParameterName); Value.HasValue())
					{
						Store->GetParameters().SetValueFloat(ParameterName, Value.GetValue() * 10.0f);
					}
				}
			}

			// Each value a play reads, then again with the executor writing Pan, as a Blueprint can.
			const auto PlayTwice = [this]() -> TArray<float>
			{
				FSubsonicExecutorHostTestAction::GetResolvedValues().Reset();
				FExecutorHost Host;
				if (Host.Start(*GetTransientPackage(), Spawner.GetWorld(), *Collection))
				{
					Host.GetExecutor()->ExecuteEvent(Core::PlayEventName, FSubsonicParameterStore());
					FSubsonicParameterStore Written;
					Written.GetParameters().AddProperty("Pan", EPropertyBagPropertyType::Float);
					Written.GetParameters().SetValueFloat("Pan", 9.0f);
					Host.GetExecutor()->SetParameters(MoveTemp(Written));
					Host.GetExecutor()->ExecuteEvent(Core::PlayEventName, FSubsonicParameterStore());
				}
				return FSubsonicExecutorHostTestAction::GetResolvedValues();
			};

			const TArray<float> Editor = PlayTwice();

			// The collection as a cooked build loads it: each store pruned as a cooking save prunes it, and inheritance
			// flattened as its PostLoad flattens it, with no ancestor left to walk.
			EventParameters = EventParameters.MakeCookedCopy();
			Definition.GetMutableParameters() = Definition.GetParameters().MakeCookedCopy();
			ParentParameters = ParentParameters.MakeCookedCopy();
			Definition.FlattenInheritedContentForRuntime();
			ASSERT_THAT(IsTrue(Definition.RemoveReferencedCollectionById(Parent->GetDefinition().GetCollectionId())));
			const TArray<float> Cooked = PlayTwice();

			// The parent's Level and the collection's Gain play over the private ones, an executor write reaches Pan, and
			// Pan, Pitch and Rate otherwise play their seeded constants, in both.
			const TArray<float> Expected = { 30.0f, 20.0f, 4.0f, 6.0f, 1.0f, 30.0f, 20.0f, 9.0f, 6.0f, 1.0f };
			ASSERT_THAT(IsTrue(Editor == Expected));
			ASSERT_THAT(IsTrue(Cooked == Expected));
		}

		TEST_METHOD(AStoreLoadedWithoutEditorOnlyDataReadsEachOfItsParametersAsPublic)
		{
			using namespace ExecutorHostTestPrivate;

			// A store as a cook saves it: its Public parameters, without the editor-only access levels.
			FSubsonicParameterStore Authored;
			AddFloat(Authored, "Level", 3.0f, ESubsonicMemberAccess::Public);
			FSubsonicParameterStore Cooked = Authored.MakeCookedCopy();

			TArray<uint8> Data;
			FMemoryWriter Writer(Data);
			FObjectAndNameAsStringProxyArchive WriterProxy(Writer, false);
			WriterProxy.SetFilterEditorOnly(true);
			FSubsonicParameterStore::StaticStruct()->SerializeItem(WriterProxy, &Cooked, nullptr);

			FMemoryReader Reader(Data);
			FObjectAndNameAsStringProxyArchive ReaderProxy(Reader, false);
			ReaderProxy.SetFilterEditorOnly(true);
			ReaderProxy.SetCustomVersions(WriterProxy.GetCustomVersions());
			FSubsonicParameterStore Loaded;
			FSubsonicParameterStore::StaticStruct()->SerializeItem(ReaderProxy, &Loaded, nullptr);

			ASSERT_THAT(IsNotNull(Loaded.FindPropertyDescByName("Level")));
			ASSERT_THAT(IsTrue(Loaded.GetMemberAccess("Level") == ESubsonicMemberAccess::Public));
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
