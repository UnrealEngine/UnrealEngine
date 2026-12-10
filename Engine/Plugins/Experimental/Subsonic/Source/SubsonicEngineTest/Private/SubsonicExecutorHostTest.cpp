// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
#include "StandardDataStores/SubsonicStandardDataStoreHandles.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "Sound/SoundWave.h"
#include "UObject/Package.h"
#include "UObject/ScriptInterface.h"
#include "UObject/SoftObjectPath.h"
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

	TArray<FSubsonicObservingTestAction::FNotification>& FSubsonicObservingTestAction::GetNotifications()
	{
		static TArray<FNotification> Notifications;
		return Notifications;
	}

	bool FSubsonicObservingTestAction::ObservesBoundValue(const FName PropertyPath, uint32& OutKey) const
	{
		if (PropertyPath != GET_MEMBER_NAME_CHECKED(FSubsonicObservingTestAction, Level))
		{
			return false;
		}

		OutKey = LevelKey;
		return true;
	}

	void FSubsonicObservingTestAction::OnBoundValuesChanged(const Core::FSubsonicExecutor& InExecutor, const Core::FActionHandle& InHandle, const Core::FExecutorContext& InContext, TConstArrayView<Core::FObservedBindingChange> Changes) const
	{
		FNotification Notification
		{
			.Action = InHandle,
			.Level = ResolveParameter<float>(InContext, GET_MEMBER_NAME_CHECKED(FSubsonicObservingTestAction, Level))
		};
		for (const Core::FObservedBindingChange& Change : Changes)
		{
			Notification.ParameterNames.Add(Change.ParameterName);
			Notification.PropertyPaths.Add(Change.PropertyPath);
			Notification.Keys.Add(Change.Key);
		}
		GetNotifications().Add(MoveTemp(Notification));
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

			// The event's own Public parameter, which an execution takes a value for.
			Core::FSubsonicEvent* Event = Collection->GetMutableDefinition().FindMutableEvent(EventHandle);
			ASSERT_THAT(IsNotNull(Event));
			CA_ASSUME(Event);
			AddFloat(GetEventParameters(*Event), TestParameterName, 1.0f, ESubsonicMemberAccess::Public);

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

		TEST_METHOD(ValidationWarnsOfACollectionsPrivateParameterAnInheritedPublicOneReplaces)
		{
			using namespace ExecutorHostTestPrivate;

			// A parent's public Level, which the collection overrides with a private one: the public one replaces it. The
			// event's own private Gain, which the collection's public Gain shares a name with, the collection's private Pitch
			// over the parent's public Pitch of another type, and the event's private Pan are the constants their bindings
			// play.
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
			// the event part empty for a collection parameter, so a warning about an event's parameter would show.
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

			ASSERT_THAT(AreEqual(FString(TEXT(".Level")), FindOverriddenParameters()));

			// Made public, the override plays, and nothing warns.
			Definition.GetMutableParameters().SetMemberAccess("Level", ESubsonicMemberAccess::Public);
			ASSERT_THAT(AreEqual(FString(), FindOverriddenParameters()));
		}

		TEST_METHOD(ABindingPlaysTheSameValueInTheEditorAsInItsCollectionCooked)
		{
			using namespace ExecutorHostTestPrivate;

			// A parent's public Level, which the collection overrides with a private one; the collection's public Gain,
			// which the event's own private Gain shadows; the event's private Pan, which no executor write of its name
			// reaches; the collection's private Pitch, which overrides the parent's public Pitch of another type; and the
			// event's private Rate under the collection's public Rate of another type, which overrides the parent's public
			// Rate of the event's type.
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

			// The tooling names the parameter that plays: the parent's Level, and the private constants of Gain, Pitch and
			// Rate, the event's own Gain and Rate before the collection's.
			const FProperty* ValueProperty = FSubsonicExecutorHostTestAction::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FSubsonicExecutorHostTestAction, Value));
			ASSERT_THAT(IsNotNull(ValueProperty));
			CA_ASSUME(ValueProperty);
			ASSERT_THAT(IsTrue(Core::BindingUtils::FindBindingSource(Definition, Event, "Level", *ValueProperty).Store == &ParentParameters));
			ASSERT_THAT(IsTrue(Core::BindingUtils::FindBindingSource(Definition, Event, "Gain", *ValueProperty).Store == &EventParameters));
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

			// Each value a play reads, then again after a write of Pan and Gain on the executor. The executor drops Pan, as no
			// script writes a Private parameter, and takes the collection's public Gain, which the event's own Gain shadows.
			TestRunner->AddExpectedMessagePlain(TEXT("script writes only those"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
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
					Written.GetParameters().AddProperty("Gain", EPropertyBagPropertyType::Float);
					Written.GetParameters().SetValueFloat("Gain", 9.0f);
					Host.GetExecutor()->SetParameters(MoveTemp(Written));
					Host.GetExecutor()->ExecuteEvent(Core::PlayEventName, FSubsonicParameterStore());
				}
				return FSubsonicExecutorHostTestAction::GetResolvedValues();
			};

			const TArray<float> Editor = PlayTwice();

			// The collection as a cooked build loads it: the event and each store pruned as a cooking save prunes them, the
			// event without the bindings its own private parameters drive, and inheritance flattened as its PostLoad flattens
			// it, with no ancestor left to walk.
			*Event = Event->MakeCookedCopy();
			Definition.GetMutableParameters() = Definition.GetParameters().MakeCookedCopy();
			ParentParameters = ParentParameters.MakeCookedCopy();
			Definition.FlattenInheritedContentForRuntime();
			ASSERT_THAT(IsTrue(Definition.RemoveReferencedCollectionById(Parent->GetDefinition().GetCollectionId())));
			const TArray<float> Cooked = PlayTwice();

			// The parent's Level plays over the collection's private one, and Gain, Pan, Pitch and Rate play their seeded
			// constants, in both, the writes of Pan and Gain included.
			const TArray<float> Expected = { 30.0f, 7.0f, 4.0f, 6.0f, 1.0f, 30.0f, 7.0f, 4.0f, 6.0f, 1.0f };
			ASSERT_THAT(IsTrue(Editor == Expected));
			ASSERT_THAT(IsTrue(Cooked == Expected));
		}

		TEST_METHOD(ScriptWritesOnlyPublicParameters)
		{
			using namespace ExecutorHostTestPrivate;

			// The collection's public Level and private Constant, and the event's own public Gain and private Pan, each bound to
			// the value of an action of its own.
			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			AddFloat(Definition.GetMutableParameters(), "Level", 1.0f, ESubsonicMemberAccess::Public);
			AddFloat(Definition.GetMutableParameters(), "Constant", 2.0f, ESubsonicMemberAccess::Private);
			const Core::FEventHandle EventHandle{ .Collection = Collection->GetHandle(), .EventName = Core::PlayEventName };
			Core::FSubsonicEvent* Event = Definition.FindMutableEvent(EventHandle);
			ASSERT_THAT(IsNotNull(Event));
			CA_ASSUME(Event);
			AddFloat(GetEventParameters(*Event), "Gain", 3.0f, ESubsonicMemberAccess::Public);
			AddFloat(GetEventParameters(*Event), "Pan", 4.0f, ESubsonicMemberAccess::Private);
			const FName ParameterNames[] = { "Level", "Constant", "Gain", "Pan" };
			for (const FName ParameterName : ParameterNames)
			{
				FSubsonicExecutorHostTestAction TestAction;
				TestAction.AddPropertyBinding(ParameterName, GET_MEMBER_NAME_CHECKED(FSubsonicExecutorHostTestAction, Value));
				if (Core::FSubsonicEventActionDefinition* ActionDefinition = Definition.AddAction(EventHandle))
				{
					ActionDefinition->SetAction(TInstancedStruct<Core::FSubsonicEventActionBase>::Make<FSubsonicExecutorHostTestAction>(TestAction));
				}
			}
			Definition.BindAllParameters();

			// A handle, even one marked Public, which no script writes either, since it names an object rather than holding a value.
			Definition.GetMutableParameters().GetParameters().AddProperty("Music", EPropertyBagPropertyType::Struct, FGeneratorSourceHandle::StaticStruct());
			Definition.GetMutableParameters().SetMemberAccess("Music", ESubsonicMemberAccess::Public);

			FExecutorHost Host;
			ASSERT_THAT(IsTrue(Host.Start(*GetTransientPackage(), Spawner.GetWorld(), *Collection)));
			USubsonicEventCollectionExecutor* Executor = Host.GetExecutor();
			ASSERT_THAT(IsNotNull(Executor));
			CA_ASSUME(Executor);
			const auto MakeStore = [&ParameterNames](const float Offset)
			{
				FSubsonicParameterStore Store;
				for (const FName ParameterName : ParameterNames)
				{
					Store.GetParameters().AddProperty(ParameterName, EPropertyBagPropertyType::Float);
					Store.GetParameters().SetValueFloat(ParameterName, Offset);
				}
				Store.GetParameters().AddProperty("Undeclared", EPropertyBagPropertyType::Float);
				Store.GetParameters().AddProperty("Music", EPropertyBagPropertyType::Float);
				return Store;
			};

			// A write on the executor keeps only the collection's public Level, which Set Collection Parameters offers, and an
			// execution only the event's public Gain, which Execute Subsonic Event offers: a Private parameter is a constant of
			// authoring, which no script writes.
			TestRunner->AddExpectedMessagePlain(TEXT("script writes only those"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
			Executor->SetParameters(MakeStore(10.0f));
			const FSubsonicParameterStore& Written = Executor->GetExecutor().GetParameters();
			ASSERT_THAT(IsNotNull(Written.FindPropertyDescByName("Level")));
			for (const FName Dropped : { FName("Constant"), FName("Gain"), FName("Pan"), FName("Undeclared"), FName("Music") })
			{
				ASSERT_THAT(IsNull(Written.FindPropertyDescByName(Dropped)));
			}

			FSubsonicExecutorHostTestAction::GetResolvedValues().Reset();
			ASSERT_THAT(IsTrue(Executor->ExecuteEvent(Core::PlayEventName, MakeStore(20.0f))));
			const TArray<float> Expected = { 10.0f, 2.0f, 20.0f, 4.0f };
			ASSERT_THAT(IsTrue(FSubsonicExecutorHostTestAction::GetResolvedValues() == Expected));
		}

		TEST_METHOD(AChangedPublicCollectionParameterReachesOnlyTheActionsThatObserveABindingOnIt)
		{
			using namespace ExecutorHostTestPrivate;
			using FNotification = FSubsonicObservingTestAction::FNotification;

			// The writes of the private Constant are dropped, as no script writes a Private parameter.
			TestRunner->AddExpectedMessagePlain(TEXT("script writes only those"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);

			// The collection's public Level and private Constant, and its public Gain, which the event's own public Gain
			// shares a name with.
			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			AddFloat(Definition.GetMutableParameters(), "Level", 1.0f, ESubsonicMemberAccess::Public);
			AddFloat(Definition.GetMutableParameters(), "Constant", 2.0f, ESubsonicMemberAccess::Private);
			AddFloat(Definition.GetMutableParameters(), "Gain", 3.0f, ESubsonicMemberAccess::Public);
			const Core::FEventHandle EventHandle{ .Collection = Collection->GetHandle(), .EventName = Core::PlayEventName };
			Core::FSubsonicEvent* Event = Definition.FindMutableEvent(EventHandle);
			ASSERT_THAT(IsNotNull(Event));
			CA_ASSUME(Event);
			AddFloat(GetEventParameters(*Event), "Gain", 4.0f, ESubsonicMemberAccess::Public);

			// Action 0 observes Level bound to Level, beside Unobserved bound to it too. Action 1 observes Level bound to the
			// private Constant, and 2 Level bound to Gain, which the event passes. Action 3 binds Level and observes nothing,
			// and 4 observes Level bound to Level but is disabled.
			const auto AddObserving = [&Definition, &EventHandle](const FName ParameterName, const bool bAlsoUnobserved, const bool bEnabled)
			{
				FSubsonicObservingTestAction Action;
				Action.AddPropertyBinding(ParameterName, GET_MEMBER_NAME_CHECKED(FSubsonicObservingTestAction, Level));
				if (bAlsoUnobserved)
				{
					Action.AddPropertyBinding(ParameterName, GET_MEMBER_NAME_CHECKED(FSubsonicObservingTestAction, Unobserved));
				}
				if (Core::FSubsonicEventActionDefinition* ActionDefinition = Definition.AddAction(EventHandle))
				{
					ActionDefinition->SetAction(TInstancedStruct<Core::FSubsonicEventActionBase>::Make<FSubsonicObservingTestAction>(Action));
					ActionDefinition->SetEnabled(bEnabled);
				}
			};
			AddObserving("Level", /*bAlsoUnobserved*/ true, /*bEnabled*/ true);
			AddObserving("Constant", /*bAlsoUnobserved*/ false, /*bEnabled*/ true);
			AddObserving("Gain", /*bAlsoUnobserved*/ false, /*bEnabled*/ true);
			FSubsonicExecutorHostTestAction NonObserving;
			NonObserving.AddPropertyBinding("Level", GET_MEMBER_NAME_CHECKED(FSubsonicExecutorHostTestAction, Value));
			Core::FSubsonicEventActionDefinition* NonObservingDefinition = Definition.AddAction(EventHandle);
			ASSERT_THAT(IsNotNull(NonObservingDefinition));
			CA_ASSUME(NonObservingDefinition);
			NonObservingDefinition->SetAction(TInstancedStruct<Core::FSubsonicEventActionBase>::Make<FSubsonicExecutorHostTestAction>(NonObserving));
			AddObserving("Level", /*bAlsoUnobserved*/ false, /*bEnabled*/ false);
			Definition.BindAllParameters();

			FExecutorHost Host;
			ASSERT_THAT(IsTrue(Host.Start(*GetTransientPackage(), Spawner.GetWorld(), *Collection)));
			USubsonicEventCollectionExecutor* Executor = Host.GetExecutor();
			ASSERT_THAT(IsNotNull(Executor));
			CA_ASSUME(Executor);
			const auto Write = [Executor](const FName Name, const float Value, const ESubsonicParameterSetMode Mode)
			{
				FSubsonicParameterStore Written;
				Written.GetParameters().AddProperty(Name, EPropertyBagPropertyType::Float);
				Written.GetParameters().SetValueFloat(Name, Value);
				Executor->SetParameters(MoveTemp(Written), Mode);
			};

			TArray<FNotification>& Notifications = FSubsonicObservingTestAction::GetNotifications();
			Notifications.Reset();

			// Script raises Level: action 0 hears of its observed path once, and reads the new value.
			Write("Level", 5.0f, ESubsonicParameterSetMode::Merge);
			ASSERT_THAT(AreEqual(1, Notifications.Num()));
			ASSERT_THAT(IsTrue(Notifications[0].Action == (Core::FActionHandle{ .Event = EventHandle, .Index = 0 })));
			ASSERT_THAT(IsTrue(Notifications[0].PropertyPaths == TArray<FName>{ GET_MEMBER_NAME_CHECKED(FSubsonicObservingTestAction, Level) }));
			ASSERT_THAT(IsTrue(Notifications[0].ParameterNames == TArray<FName>{ FName("Level") }));
			ASSERT_THAT(IsTrue(Notifications[0].Keys == TArray<uint32>{ FSubsonicObservingTestAction::LevelKey }));
			ASSERT_THAT(IsTrue(Notifications[0].Level == 5.0f));

			// The value Level holds already changes nothing, and neither does a write of the private Constant, or of Gain,
			// which the event passes anew with each execution.
			Write("Level", 5.0f, ESubsonicParameterSetMode::Merge);
			Write("Constant", 7.0f, ESubsonicParameterSetMode::Merge);
			Write("Gain", 8.0f, ESubsonicParameterSetMode::Merge);
			ASSERT_THAT(AreEqual(1, Notifications.Num()));

			// Clearing the executor's Level brings the collection's back, as does a replace that leaves Level out, or clearing
			// every parameter.
			ASSERT_THAT(IsTrue(Executor->ClearParameter("Level")));
			ASSERT_THAT(AreEqual(2, Notifications.Num()));
			ASSERT_THAT(IsTrue(Notifications[1].Level == 1.0f));
			Write("Level", 6.0f, ESubsonicParameterSetMode::Merge);
			Write("Constant", 9.0f, ESubsonicParameterSetMode::Replace);
			ASSERT_THAT(AreEqual(4, Notifications.Num()));
			ASSERT_THAT(IsTrue(Notifications[3].Level == 1.0f));
			Write("Level", 7.0f, ESubsonicParameterSetMode::Merge);
			ASSERT_THAT(IsTrue(Executor->ClearAllParameters()));
			ASSERT_THAT(AreEqual(6, Notifications.Num()));
			ASSERT_THAT(IsTrue(Notifications[5].Level == 1.0f));

			// An edit of a collection parameter's value in the editor reaches the actions observing a binding on it, a private
			// one's included, which read the value seeding copied in.
			Notifications.Reset();
			Definition.GetMutableParameters().GetParameters().SetValueFloat("Constant", 12.0f);
			Definition.BindAllParameters();
			const FName EditedNames[] = { "Constant" };
			Executor->GetExecutor().NotifyCollectionParametersEdited(EditedNames);
			ASSERT_THAT(AreEqual(1, Notifications.Num()));
			ASSERT_THAT(IsTrue(Notifications[0].Action == (Core::FActionHandle{ .Event = EventHandle, .Index = 1 })));
			ASSERT_THAT(IsTrue(Notifications[0].Level == 12.0f));
		}

		TEST_METHOD(AWriteOfAPublicCollectionParameterReachesNoBindingTheEventsOwnPrivateParameterOfItsNameDrives)
		{
			using namespace ExecutorHostTestPrivate;
			using FNotification = FSubsonicObservingTestAction::FNotification;

			// The collection's public Gain and Level, and the event's own private Gain, which shadows the collection's.
			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			AddFloat(Definition.GetMutableParameters(), "Gain", 1.0f, ESubsonicMemberAccess::Public);
			AddFloat(Definition.GetMutableParameters(), "Level", 2.0f, ESubsonicMemberAccess::Public);
			const Core::FEventHandle EventHandle{ .Collection = Collection->GetHandle(), .EventName = Core::PlayEventName };
			Core::FSubsonicEvent* Event = Definition.FindMutableEvent(EventHandle);
			ASSERT_THAT(IsNotNull(Event));
			CA_ASSUME(Event);
			AddFloat(GetEventParameters(*Event), "Gain", 4.0f, ESubsonicMemberAccess::Private);

			// Action 0 observes Level bound to Gain, and action 1 Level bound to Level.
			const FName LevelPath = GET_MEMBER_NAME_CHECKED(FSubsonicObservingTestAction, Level);
			for (const FName ParameterName : { FName("Gain"), FName("Level") })
			{
				FSubsonicObservingTestAction Action;
				Action.AddPropertyBinding(ParameterName, LevelPath);
				Core::FSubsonicEventActionDefinition* ActionDefinition = Definition.AddAction(EventHandle);
				ASSERT_THAT(IsNotNull(ActionDefinition));
				CA_ASSUME(ActionDefinition);
				ActionDefinition->SetAction(TInstancedStruct<Core::FSubsonicEventActionBase>::Make<FSubsonicObservingTestAction>(Action));
			}
			Definition.BindAllParameters();

			// Seeding copies in the event's own Gain.
			const FSubsonicObservingTestAction* GainAction = Event->GetActionCollection()[0].GetAction().GetPtr<FSubsonicObservingTestAction>();
			ASSERT_THAT(IsNotNull(GainAction));
			CA_ASSUME(GainAction);
			ASSERT_THAT(IsTrue(GainAction->Level == 4.0f));

			FExecutorHost Host;
			ASSERT_THAT(IsTrue(Host.Start(*GetTransientPackage(), Spawner.GetWorld(), *Collection)));
			USubsonicEventCollectionExecutor* Executor = Host.GetExecutor();
			ASSERT_THAT(IsNotNull(Executor));
			CA_ASSUME(Executor);
			const auto Write = [Executor](const FName Name, const float Value)
			{
				FSubsonicParameterStore Written;
				Written.GetParameters().AddProperty(Name, EPropertyBagPropertyType::Float);
				Written.GetParameters().SetValueFloat(Name, Value);
				Executor->SetParameters(MoveTemp(Written), ESubsonicParameterSetMode::Merge);
			};

			// A write of Gain reaches no action, as the event's own Gain drives action 0's binding, and a write of Level
			// reaches action 1.
			TArray<FNotification>& Notifications = FSubsonicObservingTestAction::GetNotifications();
			Notifications.Reset();
			Write("Gain", 8.0f);
			ASSERT_THAT(AreEqual(0, Notifications.Num()));
			Write("Level", 5.0f);
			ASSERT_THAT(AreEqual(1, Notifications.Num()));
			ASSERT_THAT(IsTrue(Notifications[0].Action == (Core::FActionHandle{ .Event = EventHandle, .Index = 1 })));

			// A cook moves action 0's binding, which the event's own Gain drives, under the constant key, which no parameter
			// holds, keeps action 1's, and strips the event's Gain.
			const Core::FSubsonicEvent Cooked = Event->MakeCookedCopy();
			const TArray<Core::FSubsonicEventActionDefinition>& CookedActions = Cooked.GetActionCollection();
			ASSERT_THAT(AreEqual(2, CookedActions.Num()));
			ASSERT_THAT(IsTrue(CookedActions[0].GetAction().GetPtr()->GetBoundParameterForProperty(LevelPath) == Core::BindingUtils::GetConstantBindingName()));
			ASSERT_THAT(IsTrue(CookedActions[1].GetAction().GetPtr()->GetBoundParameterForProperty(LevelPath) == FName("Level")));
			ASSERT_THAT(IsNull(Cooked.GetParameters().FindPropertyDescByName("Gain")));

			// The editor's event keeps every binding.
			ASSERT_THAT(IsTrue(GainAction->GetBoundParameterForProperty(LevelPath) == FName("Gain")));
		}

		TEST_METHOD(AnEventsOwnPrivateParameterSetsAFieldInsideAStructABindingSuppliesInTheEditorAndCooked)
		{
			using namespace ExecutorHostTestPrivate;

			// The collection's public Bank, a container whose shared level is -12 and shared pitch 7, and the event's own
			// private Level of -3.
			FSoundContainer Bank;
			Bank.ContainerData.GetMutable<FSoundContainerPlaybackData>().Volume = -12.0f;
			Bank.ContainerData.GetMutable<FSoundContainerPlaybackData>().PitchShift = 7.0f;
			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			FSubsonicParameterStore& CollectionParameters = Definition.GetMutableParameters();
			CollectionParameters.GetParameters().AddProperty("Bank", EPropertyBagPropertyType::Struct, FSoundContainer::StaticStruct());
			ASSERT_THAT(IsTrue(CollectionParameters.GetParameters().SetValueStruct("Bank", FConstStructView::Make(Bank)) == EPropertyBagResult::Success));
			CollectionParameters.SetMemberAccess("Bank", ESubsonicMemberAccess::Public);
			const Core::FEventHandle EventHandle{ .Collection = Collection->GetHandle(), .EventName = Core::PlayEventName };
			Core::FSubsonicEvent* Event = Definition.FindMutableEvent(EventHandle);
			ASSERT_THAT(IsNotNull(Event));
			CA_ASSUME(Event);
			FSubsonicParameterStore& EventParameters = GetEventParameters(*Event);
			AddFloat(EventParameters, "Level", -3.0f, ESubsonicMemberAccess::Private);

			// An action whose sounds Bank supplies, and whose shared level inside them the event's Level sets, seeded as the
			// editor seeds them.
			const FName LevelPath = "Sounds.ContainerData.Volume";
			FSubsonicResolveTestAction Action;
			Action.AddPropertyBinding("Bank", GET_MEMBER_NAME_CHECKED(FSubsonicResolveTestAction, Sounds));
			Action.AddPropertyBinding("Level", LevelPath);
			Core::FSubsonicEventActionDefinition* ActionDefinition = Definition.AddAction(EventHandle);
			ASSERT_THAT(IsNotNull(ActionDefinition));
			CA_ASSUME(ActionDefinition);
			ActionDefinition->SetAction(TInstancedStruct<Core::FSubsonicEventActionBase>::Make<FSubsonicResolveTestAction>(Action));
			Definition.BindAllParameters();

			// The read in the editor: the event's own store, then the collection's.
			Core::FExecutorContext Context;
			Context.ParameterStores = { &EventParameters, &CollectionParameters };
			Context.EventStore = &EventParameters;
			Context.CollectionStores = { &CollectionParameters };
			Context.ActionScriptStruct = FSubsonicResolveTestAction::StaticStruct();

			// Bank supplies the container, the shared pitch included, and the event's Level its shared level: the nearer
			// binding sets it, though the event's Level is a constant no read at runtime finds.
			const FSubsonicResolveTestAction* Stored = Event->GetActionCollection()[0].GetAction().GetPtr<FSubsonicResolveTestAction>();
			ASSERT_THAT(IsNotNull(Stored));
			CA_ASSUME(Stored);
			const FSoundContainer EditorSounds = Stored->ResolveSounds(Context);
			const FSoundContainerPlaybackData& EditorData = EditorSounds.ContainerData.Get<FSoundContainerPlaybackData>();
			ASSERT_THAT(IsNear(-3.0f, EditorData.Volume, UE_KINDA_SMALL_NUMBER));
			ASSERT_THAT(IsNear(7.0f, EditorData.PitchShift, UE_KINDA_SMALL_NUMBER));

			// A cook keeps the level's binding under the constant key, which no parameter holds, and strips the event's Level.
			const Core::FSubsonicEvent Cooked = Event->MakeCookedCopy();
			const FSubsonicResolveTestAction* CookedAction = Cooked.GetActionCollection()[0].GetAction().GetPtr<FSubsonicResolveTestAction>();
			ASSERT_THAT(IsNotNull(CookedAction));
			CA_ASSUME(CookedAction);
			ASSERT_THAT(IsTrue(CookedAction->GetBoundParameterForProperty(LevelPath) == Core::BindingUtils::GetConstantBindingName()));
			ASSERT_THAT(IsNull(Cooked.GetParameters().FindPropertyDescByName("Level")));

			// The cooked read plays the same: Bank's container with the event's level, which seeding copied in.
			const FSubsonicParameterStore CookedCollectionParameters = CollectionParameters.MakeCookedCopy();
			Core::FExecutorContext CookedContext;
			CookedContext.ParameterStores = { &Cooked.GetParameters(), &CookedCollectionParameters };
			CookedContext.EventStore = &Cooked.GetParameters();
			CookedContext.CollectionStores = { &CookedCollectionParameters };
			CookedContext.ActionScriptStruct = FSubsonicResolveTestAction::StaticStruct();
			const FSoundContainer CookedSounds = CookedAction->ResolveSounds(CookedContext);
			const FSoundContainerPlaybackData& CookedData = CookedSounds.ContainerData.Get<FSoundContainerPlaybackData>();
			ASSERT_THAT(IsNear(-3.0f, CookedData.Volume, UE_KINDA_SMALL_NUMBER));
			ASSERT_THAT(IsNear(7.0f, CookedData.PitchShift, UE_KINDA_SMALL_NUMBER));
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

		TEST_METHOD(AMergeTakesTheClassOfASoftObjectParameterAlongWithItsValue)
		{
			// A store holding Wave as a soft object of any class, and a merge naming it a soft SoundWave: the store takes the
			// merge's class with its value, so a binding on a SoundWave can read it.
			FSubsonicParameterStore Store;
			Store.GetParameters().AddProperty("Wave", EPropertyBagPropertyType::SoftObject, UObject::StaticClass());
			FSubsonicParameterStore Incoming;
			Incoming.GetParameters().AddProperty("Wave", EPropertyBagPropertyType::SoftObject, USoundWave::StaticClass());
			const FSoftObjectPath WavePath(TEXT("/Game/Audio/Test.Test"));
			ASSERT_THAT(IsTrue(Incoming.GetParameters().SetValueSoftPath("Wave", WavePath) == EPropertyBagResult::Success));

			Store.MergeFrom(Incoming);
			const FPropertyBagPropertyDesc* Desc = Store.FindPropertyDescByName("Wave");
			ASSERT_THAT(IsNotNull(Desc));
			CA_ASSUME(Desc);
			ASSERT_THAT(IsTrue(Desc->ValueTypeObject == USoundWave::StaticClass()));
			const TValueOrError<FSoftObjectPath, EPropertyBagResult> Merged = Store.GetConstParameters().GetValueSoftPath("Wave");
			ASSERT_THAT(IsTrue(Merged.HasValue() && Merged.GetValue() == WavePath));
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
