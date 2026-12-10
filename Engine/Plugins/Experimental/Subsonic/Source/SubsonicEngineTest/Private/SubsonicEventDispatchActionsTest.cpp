// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AudioDeviceManager.h"
#include "Components/ActorTestSpawner.h"
#include "CQTest.h"
#include "Sound/SoundWave.h"
#include "Sound/SoundWaveProcedural.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/PropertyBag.h"
#include "SubsonicBindingUtils.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicExecutorHost.h"
#include "SubsonicExecutorHostTestAction.h"
#include "SubsonicHandles.h"
#include "SubsonicParameterStore.h"
#include "SubsonicValidation.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtrTemplates.h"


namespace UE::Subsonic::Test
{
	namespace EventDispatchActionsTestPrivate
	{
		const FName SourceEventName("Source");
		const FName TargetEventName("Target");
		const FName EventValueName("EventValue");
		const FName CollectionValueName("CollectionValue");

		// Delay Event's header is private to SubsonicEngine, so the tests author the action by reflection.
		const UScriptStruct* GetDelayEventStruct()
		{
			return FindObject<UScriptStruct>(nullptr, TEXT("/Script/SubsonicEngine.SubsonicEventAction_DelayEvent"));
		}

		// Adds a Delay Event to the event of Handle that executes EventName at once.
		Core::FSubsonicEventActionBase* AddDelayEvent(Core::FSubsonicEventCollectionDefinition& Definition, const Core::FEventHandle& Handle, FName EventName)
		{
			const UScriptStruct* DelayEventStruct = GetDelayEventStruct();
			Core::FSubsonicEventActionDefinition* ActionDefinition = DelayEventStruct ? Definition.AddAction(Handle) : nullptr;
			if (!ActionDefinition)
			{
				return nullptr;
			}

			TInstancedStruct<Core::FSubsonicEventActionBase> Action;
			Action.InitializeAsScriptStruct(DelayEventStruct);
			ActionDefinition->SetAction(MoveTemp(Action));

			Core::FSubsonicEventActionBase* DelayEvent = ActionDefinition->GetMutableActionBase();
			CastFieldChecked<FNameProperty>(DelayEventStruct->FindPropertyByName(TEXT("EventName")))->SetPropertyValue_InContainer(DelayEvent, EventName);
			CastFieldChecked<FFloatProperty>(DelayEventStruct->FindPropertyByName(TEXT("Delay")))->SetPropertyValue_InContainer(DelayEvent, 0.0f);
			return DelayEvent;
		}

		FInstancedPropertyBag& GetParameterOverrides(Core::FSubsonicEventActionBase& DelayEvent)
		{
			const Core::BindingUtils::FResolvedActionProperty Overrides = Core::BindingUtils::ResolvePropertyByPath(&DelayEvent, GetDelayEventStruct(), TEXT("ParameterOverrides.Parameters"));
			check(Overrides.ValueAddress);
			return *static_cast<FInstancedPropertyBag*>(const_cast<void*>(Overrides.ValueAddress));
		}

		void AddFloatOverride(Core::FSubsonicEventActionBase& DelayEvent, FName Name, float Value)
		{
			FInstancedPropertyBag& Overrides = GetParameterOverrides(DelayEvent);
			Overrides.AddProperty(Name, EPropertyBagPropertyType::Float);
			Overrides.SetValueFloat(Name, Value);
		}

		// No public API authors event-own parameters, so reach the Parameters member by reflection.
		FSubsonicParameterStore& GetEventParameters(Core::FSubsonicEvent& Event)
		{
			const FStructProperty* ParametersProperty = CastField<FStructProperty>(
				Core::FSubsonicEvent::StaticStruct()->FindPropertyByName(Core::FSubsonicEvent::GetParametersPropertyName()));
			check(ParametersProperty != nullptr);
			return *ParametersProperty->ContainerPtrToValuePtr<FSubsonicParameterStore>(&Event);
		}

		void AddEventParameter(Core::FSubsonicEvent& Event, FName Name, EPropertyBagPropertyType Type, ESubsonicMemberAccess Access, const UObject* ValueTypeObject = nullptr)
		{
			FSubsonicParameterStore& Parameters = GetEventParameters(Event);
			Parameters.GetParameters().AddProperty(Name, Type, ValueTypeObject);
			Parameters.SetMemberAccess(Name, Access);
		}

		// Adds an action to the event of Handle that records the value it resolves through a binding to ParameterName.
		void AddRecordingAction(Core::FSubsonicEventCollectionDefinition& Definition, const Core::FEventHandle& Handle, FName ParameterName)
		{
			FSubsonicExecutorHostTestAction TestAction;
			TestAction.Value = 1.0f;
			TestAction.AddPropertyBinding(ParameterName, GET_MEMBER_NAME_CHECKED(FSubsonicExecutorHostTestAction, Value));

			if (Core::FSubsonicEventActionDefinition* ActionDefinition = Definition.AddAction(Handle))
			{
				ActionDefinition->SetAction(TInstancedStruct<Core::FSubsonicEventActionBase>::Make<FSubsonicExecutorHostTestAction>(TestAction));
			}
		}

		// The names of the parameters findings flag on the source event's first action. A binding to a parameter no store
		// declares is reported on its own, so those findings are left out.
		TArray<FName> GetFlaggedOverrides(const Core::FSubsonicEventCollectionDefinition& Definition)
		{
			TArray<Core::Validation::FSubsonicDataValidationContext> Findings;
			Core::Validation::ValidateDefinition(Definition, { }, Findings);

			TArray<FName> Flagged;
			for (const Core::Validation::FSubsonicDataValidationContext& Finding : Findings)
			{
				const bool bIsStaleBinding = Finding.ProducerId == Core::Validation::StaleBindingProducerId;
				if (!bIsStaleBinding && Finding.EventName == SourceEventName && Finding.ActionIndex == 0)
				{
					Flagged.Add(Finding.ParameterName);
				}
			}

			Flagged.Sort(FNameLexicalLess());
			return Flagged;
		}

		// Delay Event reaches the data store that executes its event through the executor's audio device, and a process
		// run with -nosound has none, so its executions do nothing there.
		bool HasAudioDevice()
		{
			const FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get();
			return DeviceManager && DeviceManager->GetMainAudioDeviceHandle().IsValid();
		}
	} // namespace EventDispatchActionsTestPrivate

	TEST_CLASS_WITH_FLAGS(SubsonicEventDispatchActionsTest, "Audio.Subsonic.Engine.EventDispatchActions",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	{
		FActorTestSpawner Spawner;
		USubsonicEventCollection* Collection = nullptr;
		Core::FEventHandle SourceHandle;
		Core::FEventHandle TargetHandle;

		BEFORE_EACH()
		{
			using namespace EventDispatchActionsTestPrivate;

			ASSERT_THAT(IsNotNull(GetDelayEventStruct()));

			Collection = NewObject<USubsonicEventCollection>(GetTransientPackage());
			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			ASSERT_THAT(IsNotNull(Definition.AddEvent(SourceEventName)));
			ASSERT_THAT(IsNotNull(Definition.AddEvent(TargetEventName)));

			SourceHandle = Core::FEventHandle{ .Collection = Collection->GetHandle(), .EventName = SourceEventName };
			TargetHandle = Core::FEventHandle{ .Collection = Collection->GetHandle(), .EventName = TargetEventName };
		}

		TEST_METHOD(ValidationFlagsEachOverrideTheEventDoesNotSupport)
		{
			using namespace EventDispatchActionsTestPrivate;

			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			Core::FSubsonicEvent* Target = Definition.FindMutableEvent(TargetHandle);
			ASSERT_THAT(IsNotNull(Target));
			AddEventParameter(*Target, EventValueName, EPropertyBagPropertyType::Float, ESubsonicMemberAccess::Public);
			AddEventParameter(*Target, "PrivateValue", EPropertyBagPropertyType::Float, ESubsonicMemberAccess::Private);
			AddEventParameter(*Target, "Count", EPropertyBagPropertyType::Int32, ESubsonicMemberAccess::Public);

			Core::FSubsonicEventActionBase* DelayEvent = AddDelayEvent(Definition, SourceHandle, TargetEventName);
			ASSERT_THAT(IsNotNull(DelayEvent));
			AddFloatOverride(*DelayEvent, EventValueName, 2.0f);
			AddFloatOverride(*DelayEvent, "PrivateValue", 2.0f);
			AddFloatOverride(*DelayEvent, "Count", 2.0f);
			AddFloatOverride(*DelayEvent, "Missing", 2.0f);

			const TArray<FName> Flagged = GetFlaggedOverrides(Definition);
			ASSERT_THAT(AreEqual(3, Flagged.Num()));
			ASSERT_THAT(AreEqual(FName("Count"), Flagged[0]));
			ASSERT_THAT(AreEqual(FName("Missing"), Flagged[1]));
			ASSERT_THAT(AreEqual(FName("PrivateValue"), Flagged[2]));
		}

		TEST_METHOD(ValidationSkipsAnEventItCannotKnow)
		{
			using namespace EventDispatchActionsTestPrivate;

			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();

			// An event the collection does not define, which a collection inheriting it may.
			Core::FSubsonicEventActionBase* DelayEvent = AddDelayEvent(Definition, SourceHandle, "Elsewhere");
			ASSERT_THAT(IsNotNull(DelayEvent));
			AddFloatOverride(*DelayEvent, "Missing", 2.0f);
			ASSERT_THAT(IsTrue(GetFlaggedOverrides(Definition).IsEmpty()));

			// The target defines no "Missing", which is flagged while the event name is authored...
			CastFieldChecked<FNameProperty>(GetDelayEventStruct()->FindPropertyByName(TEXT("EventName")))->SetPropertyValue_InContainer(DelayEvent, TargetEventName);
			ASSERT_THAT(AreEqual(1, GetFlaggedOverrides(Definition).Num()));

			// ...but not once it is bound, as a bound event name is known only at dispatch.
			DelayEvent->AddPropertyBinding("TargetName", "EventName");
			ASSERT_THAT(IsTrue(GetFlaggedOverrides(Definition).IsEmpty()));
		}

		TEST_METHOD(ExecutionForwardsOnlyTheOverridesTheEventSupports)
		{
			using namespace EventDispatchActionsTestPrivate;

			if (!HasAudioDevice())
			{
				TestRunner->AddWarning(TEXT("There is no audio device for Delay Event to execute its event on; skipping."));
				return;
			}

			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();

			// Public, as a play reads only a public parameter live.
			FInstancedPropertyBag& CollectionParameters = Definition.GetMutableParameters().GetParameters();
			CollectionParameters.AddProperty(CollectionValueName, EPropertyBagPropertyType::Float);
			CollectionParameters.SetValueFloat(CollectionValueName, 5.0f);
			Definition.GetMutableParameters().SetMemberAccess(CollectionValueName, ESubsonicMemberAccess::Public);

			Core::FSubsonicEvent* Target = Definition.FindMutableEvent(TargetHandle);
			ASSERT_THAT(IsNotNull(Target));
			AddEventParameter(*Target, EventValueName, EPropertyBagPropertyType::Float, ESubsonicMemberAccess::Public);
			GetEventParameters(*Target).GetParameters().SetValueFloat(EventValueName, 2.0f);
			AddRecordingAction(Definition, TargetHandle, EventValueName);
			AddRecordingAction(Definition, TargetHandle, CollectionValueName);

			// The collection parameter is not one of the event's own, so its override would shadow it if it got through.
			Core::FSubsonicEventActionBase* DelayEvent = AddDelayEvent(Definition, SourceHandle, TargetEventName);
			ASSERT_THAT(IsNotNull(DelayEvent));
			AddFloatOverride(*DelayEvent, EventValueName, 3.0f);
			AddFloatOverride(*DelayEvent, CollectionValueName, 7.0f);

			FExecutorHost Host;
			ASSERT_THAT(IsTrue(Host.Start(*GetTransientPackage(), Spawner.GetWorld(), *Collection)));

			TestRunner->AddExpectedMessagePlain(TEXT("Delay Event dropped parameter overrides"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
			FSubsonicExecutorHostTestAction::GetResolvedValues().Reset();
			ASSERT_THAT(IsTrue(Host.GetExecutor()->ExecuteEvent(SourceEventName, { })));

			const TArray<float>& ResolvedValues = FSubsonicExecutorHostTestAction::GetResolvedValues();
			ASSERT_THAT(AreEqual(2, ResolvedValues.Num()));
			ASSERT_THAT(IsTrue(ResolvedValues[0] == 3.0f));
			ASSERT_THAT(IsTrue(ResolvedValues[1] == 5.0f));
		}

		TEST_METHOD(APendingDelayKeepsTheUObjectsItForwardsUntilItEnds)
		{
			using namespace EventDispatchActionsTestPrivate;

			if (!HasAudioDevice())
			{
				TestRunner->AddWarning(TEXT("There is no audio device for Delay Event to schedule its event on; skipping."));
				return;
			}

			// Otherwise held only by the executor, which this test stops.
			const TStrongObjectPtr<USubsonicEventCollection> KeepCollection(Collection);
			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();

			const FName SoundName("Sound");
			Core::FSubsonicEvent* Target = Definition.FindMutableEvent(TargetHandle);
			ASSERT_THAT(IsNotNull(Target));
			AddEventParameter(*Target, SoundName, EPropertyBagPropertyType::Object, ESubsonicMemberAccess::Public, USoundWave::StaticClass());

			// The source event's own Public Sound, which its execution passes, as an execution takes only those.
			Core::FSubsonicEvent* Source = Definition.FindMutableEvent(SourceHandle);
			ASSERT_THAT(IsNotNull(Source));
			AddEventParameter(*Source, SoundName, EPropertyBagPropertyType::Object, ESubsonicMemberAccess::Public, USoundWave::StaticClass());

			// Bound to the value the source event executes with, so once that execution ends only the pending delay holds it.
			Core::FSubsonicEventActionBase* DelayEvent = AddDelayEvent(Definition, SourceHandle, TargetEventName);
			ASSERT_THAT(IsNotNull(DelayEvent));
			CastFieldChecked<FFloatProperty>(GetDelayEventStruct()->FindPropertyByName(TEXT("Delay")))->SetPropertyValue_InContainer(DelayEvent, 60.0f);
			GetParameterOverrides(*DelayEvent).AddProperty(SoundName, EPropertyBagPropertyType::Object, USoundWave::StaticClass());
			DelayEvent->AddPropertyBinding(SoundName, "ParameterOverrides.Parameters.Sound");

			FExecutorHost Host;
			ASSERT_THAT(IsTrue(Host.Start(*GetTransientPackage(), Spawner.GetWorld(), *Collection)));

			TWeakObjectPtr<USoundWave> Forwarded;
			{
				USoundWave* Sound = NewObject<USoundWaveProcedural>(GetTransientPackage());
				Forwarded = Sound;

				FSubsonicParameterStore Parameters;
				Parameters.GetParameters().AddProperty(SoundName, EPropertyBagPropertyType::Object, USoundWave::StaticClass());
				Parameters.GetParameters().SetValueObject(SoundName, Sound);
				ASSERT_THAT(IsTrue(Host.GetExecutor()->ExecuteEvent(SourceEventName, Parameters)));
			}

			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
			ASSERT_THAT(IsTrue(Forwarded.IsValid()));

			// Stopping the executor drops its pending delays, and with them the last reference.
			Host.Stop();
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
			ASSERT_THAT(IsFalse(Forwarded.IsValid()));
		}
	};
} // namespace UE::Subsonic::Test
