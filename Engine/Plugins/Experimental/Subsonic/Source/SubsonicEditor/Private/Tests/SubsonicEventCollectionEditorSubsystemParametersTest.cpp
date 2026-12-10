// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetToolsModule.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "CQTest.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Engine/Texture2D.h"
#include "IAssetTools.h"
#include "Misc/Guid.h"
#include "Misc/NamePermissionList.h"
#include "Misc/ScopeExit.h"
#include "ObjectTools.h"
#include "ScopedTransaction.h"
#include "Sound/SoundWave.h"
#include "StandardActions/SubsonicAction_GeneratorSource.h"
#include "StructUtils/PropertyBag.h"
#include "SubsonicBindingUtils.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionEditorSubsystem.h"
#include "SubsonicEventCollectionEdits.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicParameterStore.h"
#include "SubsonicSoundContainer.h"
#include "Tests/SubsonicEditorTestTransactions.h"
#include "UObject/Package.h"


namespace UE::Subsonic::Editor::Test
{
	namespace EventCollectionEditorSubsystemParametersTestPrivate
	{
		const FName PlayEventName = "Play";
		const FName StopEventName = "Stop";
		const FName GainName = "Gain";
		const FName LevelName = "Level";
		const FName ReleaseTimeName = "ReleaseTime";
		const FName SourceName = "Source_01";
		const FName PermissionOwner = "SubsonicEventCollectionEditorSubsystemParametersTest";
		const TCHAR* TestFolder = TEXT("/Game/SubsonicEventCollectionEditorSubsystemParametersTest");

		// AddParameter for a test that doesn't check the bindings it removes.
		FName AddTestParameter(USubsonicEventCollectionEditorSubsystem& Subsystem, USubsonicEventCollection* Collection, FName EventName, FName Name, EPropertyBagPropertyType Type, UObject* TypeObject = nullptr, bool bIsPublic = false, EPropertyBagContainerType ContainerType = EPropertyBagContainerType::None)
		{
			TArray<FSubsonicRemovedBinding> RemovedBindings;
			return Subsystem.AddParameter(Collection, EventName, Name, Type, RemovedBindings, TypeObject, bIsPublic, ContainerType);
		}

		// RenameParameter for a test that doesn't check the bindings it removes.
		FName RenameTestParameter(USubsonicEventCollectionEditorSubsystem& Subsystem, USubsonicEventCollection* Collection, FName EventName, FName Name, FName NewName)
		{
			TArray<FSubsonicRemovedBinding> RemovedBindings;
			return Subsystem.RenameParameter(Collection, EventName, Name, NewName, RemovedBindings);
		}

		// Transactional; Modify records nothing without it.
		USubsonicEventCollection* MakeCollection()
		{
			return NewObject<USubsonicEventCollection>(GetTransientPackage(), NAME_None, RF_Transactional);
		}

		// A collection that inherits from Parent, made as a script can't yet make one.
		USubsonicEventCollection* MakeChild(USubsonicEventCollection& Parent)
		{
			USubsonicEventCollection* Child = MakeCollection();
			Child->GetMutableDefinition().AddReferencedCollection(TScriptInterface<Core::ISubsonicEventCollectionCore>(&Parent));
			return Child;
		}

		const FSubsonicEventDescription* FindEvent(const FSubsonicEventCollectionDescription& Description, FName EventName)
		{
			return Description.Events.FindByPredicate([EventName](const FSubsonicEventDescription& Event) { return Event.Name == EventName; });
		}

		const FSubsonicParameterDescription* FindParameter(const TArray<FSubsonicParameterDescription>& Parameters, FName Name)
		{
			return Parameters.FindByPredicate([Name](const FSubsonicParameterDescription& Parameter) { return Parameter.Name == Name; });
		}

		// The parameters of the collection for EventName None, else of that event.
		TArray<FSubsonicParameterDescription> DescribeParameters(USubsonicEventCollectionEditorSubsystem& Subsystem, USubsonicEventCollection* Collection, FName EventName)
		{
			const FSubsonicEventCollectionDescription Description = Subsystem.DescribeEventCollection(Collection);
			if (EventName.IsNone())
			{
				return Description.Parameters;
			}
			const FSubsonicEventDescription* Event = FindEvent(Description, EventName);
			return Event ? Event->Parameters : TArray<FSubsonicParameterDescription>();
		}

		// A copy of the parameter Name of the collection for EventName None, else of that event; unset when there is none.
		TOptional<FSubsonicParameterDescription> DescribeParameter(USubsonicEventCollectionEditorSubsystem& Subsystem, USubsonicEventCollection* Collection, FName EventName, FName Name)
		{
			const TArray<FSubsonicParameterDescription> Parameters = DescribeParameters(Subsystem, Collection, EventName);
			const FSubsonicParameterDescription* Parameter = FindParameter(Parameters, Name);
			return Parameter ? TOptional<FSubsonicParameterDescription>(*Parameter) : TOptional<FSubsonicParameterDescription>();
		}

		// The parameter the property PropertyPath of an action is bound to, as DescribeEventCollection reports it.
		FName GetBinding(USubsonicEventCollectionEditorSubsystem& Subsystem, USubsonicEventCollection* Collection, FName EventName, int32 ActionIndex, FName PropertyPath)
		{
			const FSubsonicEventCollectionDescription Description = Subsystem.DescribeEventCollection(Collection);
			const FSubsonicEventDescription* Event = FindEvent(Description, EventName);
			const bool bHasAction = Event && Event->Actions.IsValidIndex(ActionIndex);
			return bHasAction ? Event->Actions[ActionIndex].Bindings.FindRef(PropertyPath) : NAME_None;
		}

		// An event of a Stop Source action whose Release Time is bound to ParameterName, unless it is None.
		void AddBoundStopEvent(USubsonicEventCollectionEditorSubsystem& Subsystem, USubsonicEventCollection* Collection, FName EventName, FName ParameterName)
		{
			Subsystem.AddEvent(Collection, EventName);
			Subsystem.AddAction(Collection, EventName, FSubsonicEventAction_GeneratorSourceStop::StaticStruct());
			if (!ParameterName.IsNone())
			{
				Subsystem.BindActionProperty(Collection, EventName, 0, ReleaseTimeName, ParameterName);
			}
		}

		bool IsObjectCase(EPropertyBagPropertyType Type)
		{
			return Type == EPropertyBagPropertyType::Object
				|| Type == EPropertyBagPropertyType::SoftObject
				|| Type == EPropertyBagPropertyType::Class
				|| Type == EPropertyBagPropertyType::SoftClass;
		}

		// RaiseScriptError only reports from inside a script frame, which a direct C++ call doesn't have.
		FString CaptureRaisedError(TFunction<void()>&& Call)
		{
			FScopedScriptExceptionCapture Capture;
			FScopedScriptExceptionCapture::CallWithinScriptContext(MoveTemp(Call));
			return Capture.GetCapturedMessage();
		}

		// Each expected pattern must match only its own error; a pattern that matches two errors claims both log lines.
		FString CaptureError(FAutomationTestBase& TestRunner, const FString& Expected, TFunction<void()>&& Call)
		{
			TestRunner.AddExpectedMessagePlain(Expected, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
			return CaptureRaisedError(MoveTemp(Call));
		}

		// The warning an edit logs for each binding it removes.
		void ExpectRemovedBindingWarnings(FAutomationTestBase& TestRunner, int32 Count)
		{
			TestRunner.AddExpectedMessagePlain(TEXT("Subsonic: removed the binding from property"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, Count);
		}
	} // namespace EventCollectionEditorSubsystemParametersTestPrivate

	TEST_CLASS_WITH_FLAGS(EventCollectionEditorSubsystemParametersTest, "Audio.Subsonic.Editor",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	{
		USubsonicEventCollectionEditorSubsystem* Subsystem = nullptr;
		TUniquePtr<FScopedTestTransactionBuffer> TransactionBuffer;

		BEFORE_EACH()
		{
			ASSERT_THAT(IsNotNull(GEditor));
			Subsystem = GEditor->GetEditorSubsystem<USubsonicEventCollectionEditorSubsystem>();
			ASSERT_THAT(IsNotNull(Subsystem));
			TransactionBuffer = MakeUnique<FScopedTestTransactionBuffer>();
		}

		AFTER_EACH()
		{
			TransactionBuffer.Reset();
		}

		TEST_METHOD(AddParameterAddsEachTypeTheTabOffersAtBothScopes)
		{
			using namespace EventCollectionEditorSubsystemParametersTestPrivate;

			struct FTypeCase
			{
				FName Name;
				EPropertyBagPropertyType Type;
				UObject* TypeObject;
			};
			const TArray<FTypeCase> Cases = {
				{ "Float", EPropertyBagPropertyType::Float, nullptr },
				{ "Double", EPropertyBagPropertyType::Double, nullptr },
				{ "Int", EPropertyBagPropertyType::Int32, nullptr },
				{ "Bool", EPropertyBagPropertyType::Bool, nullptr },
				{ "String", EPropertyBagPropertyType::String, nullptr },
				{ "Wave", EPropertyBagPropertyType::Object, USoundWave::StaticClass() },
				{ "SoftWave", EPropertyBagPropertyType::SoftObject, USoundWave::StaticClass() },
				{ "WaveClass", EPropertyBagPropertyType::Class, USoundWave::StaticClass() },
				{ "SoftWaveClass", EPropertyBagPropertyType::SoftClass, USoundWave::StaticClass() },
				{ "Sounds", EPropertyBagPropertyType::Struct, FSoundContainer::StaticStruct() }
			};

			USubsonicEventCollection* Collection = MakeCollection();
			Subsystem->AddEvent(Collection, PlayEventName);
			for (const FName EventName : { FName(), PlayEventName })
			{
				for (const FTypeCase& Case : Cases)
				{
					const FName StoredName = AddTestParameter(*Subsystem, Collection, EventName, Case.Name, Case.Type, Case.TypeObject, true /* bIsPublic */);
					ASSERT_THAT(AreEqual(Case.Name, StoredName));
				}

				const TArray<FSubsonicParameterDescription> Parameters = DescribeParameters(*Subsystem, Collection, EventName);
				ASSERT_THAT(AreEqual(Cases.Num(), Parameters.Num()));
				for (const FTypeCase& Case : Cases)
				{
					const FSubsonicParameterDescription* Parameter = FindParameter(Parameters, Case.Name);
					ASSERT_THAT(IsNotNull(Parameter));
					ASSERT_THAT(IsTrue(Parameter->Type == Case.Type));
					ASSERT_THAT(AreEqual(Case.TypeObject ? Case.TypeObject->GetPathName() : FString(), Parameter->TypeObject));
					ASSERT_THAT(IsTrue(Parameter->ContainerType == EPropertyBagContainerType::None));
					ASSERT_THAT(IsTrue(Parameter->bIsPublic));
					ASSERT_THAT(IsFalse(Parameter->bIsInherited));
				}
			}

			// Private by default, and sanitized.
			const FName StoredName = AddTestParameter(*Subsystem, Collection, NAME_None, "My Gain", EPropertyBagPropertyType::Float);
			ASSERT_THAT(AreEqual(FName("My_Gain"), StoredName));
			const TOptional<FSubsonicParameterDescription> Sanitized = DescribeParameter(*Subsystem, Collection, NAME_None, "My_Gain");
			ASSERT_THAT(IsTrue(Sanitized.IsSet()));
			ASSERT_THAT(IsFalse(Sanitized->bIsPublic));
			ASSERT_THAT(AreEqual(FString(TEXT("0.000000")), Sanitized->Value));
		}

		TEST_METHOD(AddParameterRefusesTypesTheTabDoesNotOffer)
		{
			using namespace EventCollectionEditorSubsystemParametersTestPrivate;

			USubsonicEventCollection* Collection = MakeCollection();
			struct FRefusedCase
			{
				EPropertyBagPropertyType Type;
				UObject* TypeObject;
				const TCHAR* Expected;
			};
			const TArray<FRefusedCase> Cases = {
				{ EPropertyBagPropertyType::Name, nullptr, TEXT("doesn't offer Name parameters") },
				{ EPropertyBagPropertyType::Enum, StaticEnum<ESubsonicMemberAccess>(), TEXT("doesn't offer Enum 'ESubsonicMemberAccess' parameters") },
				{ EPropertyBagPropertyType::Enum, nullptr, TEXT("doesn't offer Enum parameters") },
				{ EPropertyBagPropertyType::Struct, TBaseStructure<FVector>::Get(), TEXT("doesn't offer Struct 'Vector' parameters") },
				{ EPropertyBagPropertyType::Struct, FSoundContainerEntry::StaticStruct(), TEXT("doesn't offer Struct 'SoundContainerEntry' parameters") },
				{ EPropertyBagPropertyType::Struct, nullptr, TEXT("Struct parameters need TypeObject") },
				{ EPropertyBagPropertyType::Struct, USoundWave::StaticClass(), TEXT("Struct parameters need TypeObject") },
				{ EPropertyBagPropertyType::Byte, nullptr, TEXT("doesn't offer Byte parameters") },
				{ EPropertyBagPropertyType::Int64, nullptr, TEXT("doesn't offer Int64 parameters") },
				{ EPropertyBagPropertyType::Text, nullptr, TEXT("doesn't offer Text parameters") },
				{ EPropertyBagPropertyType::Int8, nullptr, TEXT("doesn't offer Int8 parameters") },
				{ EPropertyBagPropertyType::Int16, nullptr, TEXT("doesn't offer Int16 parameters") },
				{ EPropertyBagPropertyType::UInt16, nullptr, TEXT("doesn't offer UInt16 parameters") },
				{ EPropertyBagPropertyType::UInt32, nullptr, TEXT("doesn't offer UInt32 parameters") },
				{ EPropertyBagPropertyType::Object, UTexture2D::StaticClass(), TEXT("'Texture2D' is not a class the Variables tab offers") },
				{ EPropertyBagPropertyType::Object, nullptr, TEXT("Object parameters need TypeObject") },
				{ EPropertyBagPropertyType::Float, USoundWave::StaticClass(), TEXT("Float parameters take no TypeObject") },
				{ EPropertyBagPropertyType::None, nullptr, TEXT("Type must be a parameter type") }
			};

			for (const FRefusedCase& Case : Cases)
			{
				const FString Error = CaptureError(*TestRunner, Case.Expected, [this, Collection, &Case]()
				{
					AddTestParameter(*Subsystem, Collection, NAME_None, GainName, Case.Type, Case.TypeObject);
				});
				ASSERT_THAT(IsTrue(Error.Contains(Case.Expected)));
			}
			ASSERT_THAT(IsTrue(DescribeParameters(*Subsystem, Collection, NAME_None).IsEmpty()));
		}

		TEST_METHOD(AddParameterRefusesBadAndTakenNames)
		{
			using namespace EventCollectionEditorSubsystemParametersTestPrivate;

			USubsonicEventCollection* Parent = MakeCollection();
			AddTestParameter(*Subsystem, Parent, NAME_None, LevelName, EPropertyBagPropertyType::Float);
			Subsystem->AddEvent(Parent, StopEventName);

			USubsonicEventCollection* Collection = MakeChild(*Parent);
			Subsystem->AddEvent(Collection, PlayEventName);
			Subsystem->AddAction(Collection, PlayEventName, FSubsonicEventAction_GeneratorSourceStop::StaticStruct());
			Subsystem->SetActionAudioHandle(Collection, PlayEventName, 0, SourceName.ToString());
			AddTestParameter(*Subsystem, Collection, NAME_None, GainName, EPropertyBagPropertyType::Float);
			AddTestParameter(*Subsystem, Collection, PlayEventName, "Fade", EPropertyBagPropertyType::Float);

			struct FRefusedCase
			{
				FName EventName;
				FName Name;
				const TCHAR* Expected;
			};
			const TArray<FRefusedCase> Cases = {
				{ NAME_None, NAME_None, TEXT("Name must not be None") },
				{ NAME_None, "Bad.Name", TEXT("'Bad.Name' holds characters a parameter name can't") },
				{ NAME_None, "gain", TEXT("already has a parameter 'gain'") },
				{ PlayEventName, "Fade", TEXT("event 'Play' already has a parameter 'Fade'") },
				{ NAME_None, PlayEventName, TEXT("'Play' is already an event") },
				{ NAME_None, SourceName, TEXT("'Source_01' is already a") },
				{ "Missing", GainName, TEXT("has no event 'Missing'") },
				{ StopEventName, GainName, TEXT("call OverrideInheritedEvent to edit it") }
			};

			for (const FRefusedCase& Case : Cases)
			{
				const FString Error = CaptureError(*TestRunner, Case.Expected, [this, Collection, &Case]()
				{
					AddTestParameter(*Subsystem, Collection, Case.EventName, Case.Name, EPropertyBagPropertyType::Float);
				});
				ASSERT_THAT(IsTrue(Error.Contains(Case.Expected)));
			}

			FString Error = CaptureError(*TestRunner, TEXT("Collection must not be null"), [this]()
			{
				AddTestParameter(*Subsystem, nullptr, NAME_None, GainName, EPropertyBagPropertyType::Float);
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("Collection must not be null"))));

			// An inherited parameter's name overrides it, and an event parameter may share a collection parameter's name.
			AddTestParameter(*Subsystem, Collection, NAME_None, LevelName, EPropertyBagPropertyType::Float);
			AddTestParameter(*Subsystem, Collection, PlayEventName, LevelName, EPropertyBagPropertyType::Float);
			const TOptional<FSubsonicParameterDescription> Override = DescribeParameter(*Subsystem, Collection, NAME_None, LevelName);
			ASSERT_THAT(IsTrue(Override.IsSet()));
			ASSERT_THAT(IsFalse(Override->bIsInherited));
		}

		TEST_METHOD(DescribeListsInheritedParametersAndLeavesOutAudioObjects)
		{
			using namespace EventCollectionEditorSubsystemParametersTestPrivate;

			USubsonicEventCollection* Parent = MakeCollection();
			AddTestParameter(*Subsystem, Parent, NAME_None, LevelName, EPropertyBagPropertyType::Float, nullptr, true /* bIsPublic */);
			Subsystem->SetParameterValue(Parent, NAME_None, LevelName, TEXT("0.5"));
			Subsystem->AddEvent(Parent, StopEventName);
			AddTestParameter(*Subsystem, Parent, StopEventName, GainName, EPropertyBagPropertyType::Int32);

			USubsonicEventCollection* Child = MakeChild(*Parent);
			Subsystem->AddEvent(Child, PlayEventName);
			Subsystem->AddAction(Child, PlayEventName, FSubsonicEventAction_GeneratorSourceStop::StaticStruct());
			Subsystem->SetActionAudioHandle(Child, PlayEventName, 0, SourceName.ToString());
			AddTestParameter(*Subsystem, Child, NAME_None, GainName, EPropertyBagPropertyType::Bool);

			const FSubsonicEventCollectionDescription Description = Subsystem->DescribeEventCollection(Child);
			ASSERT_THAT(AreEqual(2, Description.Parameters.Num()));
			ASSERT_THAT(AreEqual(GainName, Description.Parameters[0].Name));
			ASSERT_THAT(IsFalse(Description.Parameters[0].bIsInherited));
			ASSERT_THAT(AreEqual(FString(TEXT("False")), Description.Parameters[0].Value));

			const FSubsonicParameterDescription& Inherited = Description.Parameters[1];
			ASSERT_THAT(AreEqual(LevelName, Inherited.Name));
			ASSERT_THAT(IsTrue(Inherited.bIsInherited));
			ASSERT_THAT(IsTrue(Inherited.bIsPublic));
			ASSERT_THAT(IsTrue(Inherited.InheritedFrom.Contains(Parent->GetName())));
			ASSERT_THAT(IsNear(0.5f, FCString::Atof(*Inherited.Value), 0.001f));

			const FSubsonicEventDescription* InheritedEvent = FindEvent(Description, StopEventName);
			ASSERT_THAT(IsNotNull(InheritedEvent));
			ASSERT_THAT(AreEqual(1, InheritedEvent->Parameters.Num()));
			ASSERT_THAT(IsTrue(InheritedEvent->Parameters[0].bIsInherited));
			ASSERT_THAT(IsTrue(InheritedEvent->Parameters[0].Type == EPropertyBagPropertyType::Int32));
		}

		TEST_METHOD(ParameterEditsAreOneUndoableTransactionEach)
		{
			using namespace EventCollectionEditorSubsystemParametersTestPrivate;

			USubsonicEventCollection* Collection = MakeCollection();
			Subsystem->AddEvent(Collection, PlayEventName);
			for (const FName EventName : { FName(), PlayEventName })
			{
				const int32 TransactionCount = TransactionBuffer->GetUndoableTransactionCount();
				AddTestParameter(*Subsystem, Collection, EventName, GainName, EPropertyBagPropertyType::Float);
				Subsystem->SetParameterValue(Collection, EventName, GainName, TEXT("0.25"));
				Subsystem->SetParameterPublic(Collection, EventName, GainName, true);
				RenameTestParameter(*Subsystem, Collection, EventName, GainName, LevelName);
				Subsystem->SetParameterType(Collection, EventName, LevelName, EPropertyBagPropertyType::Double);
				ASSERT_THAT(AreEqual(TransactionCount + 5, TransactionBuffer->GetUndoableTransactionCount()));

				TOptional<FSubsonicParameterDescription> Edited = DescribeParameter(*Subsystem, Collection, EventName, LevelName);
				ASSERT_THAT(IsTrue(Edited.IsSet()));
				ASSERT_THAT(IsTrue(Edited->Type == EPropertyBagPropertyType::Double));
				ASSERT_THAT(IsTrue(Edited->bIsPublic));
				ASSERT_THAT(IsNear(0.25f, FCString::Atof(*Edited->Value), 0.001f));

				// Undo walks back retype, rename, access and value in turn.
				ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
				Edited = DescribeParameter(*Subsystem, Collection, EventName, LevelName);
				ASSERT_THAT(IsTrue(Edited.IsSet()));
				ASSERT_THAT(IsTrue(Edited->Type == EPropertyBagPropertyType::Float));

				ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
				const TOptional<FSubsonicParameterDescription> Restored = DescribeParameter(*Subsystem, Collection, EventName, GainName);
				ASSERT_THAT(IsTrue(Restored.IsSet()));
				ASSERT_THAT(IsFalse(DescribeParameter(*Subsystem, Collection, EventName, LevelName).IsSet()));
				ASSERT_THAT(IsTrue(Restored->bIsPublic));

				ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
				const TOptional<FSubsonicParameterDescription> Described1 = DescribeParameter(*Subsystem, Collection, EventName, GainName);
				ASSERT_THAT(IsTrue(Described1.IsSet()));
				ASSERT_THAT(IsFalse(Described1->bIsPublic));

				ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
				const TOptional<FSubsonicParameterDescription> Described2 = DescribeParameter(*Subsystem, Collection, EventName, GainName);
				ASSERT_THAT(IsTrue(Described2.IsSet()));
				ASSERT_THAT(IsNear(0.0f, FCString::Atof(*Described2->Value), 0.001f));

				ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
				ASSERT_THAT(IsFalse(DescribeParameter(*Subsystem, Collection, EventName, GainName).IsSet()));

				// Redo brings each back.
				for (int32 Step = 0; Step < 5; ++Step)
				{
					ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
				}
				Edited = DescribeParameter(*Subsystem, Collection, EventName, LevelName);
				ASSERT_THAT(IsTrue(Edited.IsSet()));
				ASSERT_THAT(IsTrue(Edited->Type == EPropertyBagPropertyType::Double));
				ASSERT_THAT(IsTrue(Edited->bIsPublic));
				ASSERT_THAT(IsNear(0.25f, FCString::Atof(*Edited->Value), 0.001f));

				const int32 BeforeRemove = TransactionBuffer->GetUndoableTransactionCount();
				Subsystem->RemoveParameter(Collection, EventName, LevelName);
				ASSERT_THAT(AreEqual(BeforeRemove + 1, TransactionBuffer->GetUndoableTransactionCount()));
				ASSERT_THAT(IsFalse(DescribeParameter(*Subsystem, Collection, EventName, LevelName).IsSet()));
				ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
				ASSERT_THAT(IsTrue(DescribeParameter(*Subsystem, Collection, EventName, LevelName).IsSet()));
				ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
				ASSERT_THAT(IsFalse(DescribeParameter(*Subsystem, Collection, EventName, LevelName).IsSet()));
			}
		}

		TEST_METHOD(ParameterEditsThatChangeNothingMakeNoTransaction)
		{
			using namespace EventCollectionEditorSubsystemParametersTestPrivate;

			USubsonicEventCollection* Collection = MakeCollection();
			AddTestParameter(*Subsystem, Collection, NAME_None, GainName, EPropertyBagPropertyType::Float);
			const int32 TransactionCount = TransactionBuffer->GetUndoableTransactionCount();

			Subsystem->SetParameterValue(Collection, NAME_None, GainName, TEXT("0.0"));
			Subsystem->SetParameterPublic(Collection, NAME_None, GainName, false);
			Subsystem->SetParameterType(Collection, NAME_None, GainName, EPropertyBagPropertyType::Float);
			ASSERT_THAT(AreEqual(GainName, RenameTestParameter(*Subsystem, Collection, NAME_None, GainName, "gain")));
			ASSERT_THAT(AreEqual(TransactionCount, TransactionBuffer->GetUndoableTransactionCount()));
		}

		TEST_METHOD(SetParameterValueImportsTextAndRefusesBadValues)
		{
			using namespace EventCollectionEditorSubsystemParametersTestPrivate;

			USubsonicEventCollection* Collection = MakeCollection();
			AddTestParameter(*Subsystem, Collection, NAME_None, GainName, EPropertyBagPropertyType::Float);
			AddTestParameter(*Subsystem, Collection, NAME_None, "Enabled", EPropertyBagPropertyType::Bool);
			AddTestParameter(*Subsystem, Collection, NAME_None, "Label", EPropertyBagPropertyType::String);
			AddTestParameter(*Subsystem, Collection, NAME_None, "Wave", EPropertyBagPropertyType::Object, USoundWave::StaticClass());

			USoundWave* Sound = NewObject<USoundWave>(GetTransientPackage());
			Subsystem->SetParameterValue(Collection, NAME_None, GainName, TEXT("0.75"));
			Subsystem->SetParameterValue(Collection, NAME_None, "Enabled", TEXT("True"));
			Subsystem->SetParameterValue(Collection, NAME_None, "Label", TEXT("Hello World"));
			Subsystem->SetParameterValue(Collection, NAME_None, "Wave", Sound->GetPathName());

			const TArray<FSubsonicParameterDescription> Parameters = DescribeParameters(*Subsystem, Collection, NAME_None);
			const FSubsonicParameterDescription* Found3 = FindParameter(Parameters, GainName);
			ASSERT_THAT(IsNotNull(Found3));
			ASSERT_THAT(IsNear(0.75f, FCString::Atof(*Found3->Value), 0.001f));
			const FSubsonicParameterDescription* Found4 = FindParameter(Parameters, "Enabled");
			ASSERT_THAT(IsNotNull(Found4));
			ASSERT_THAT(AreEqual(FString(TEXT("True")), Found4->Value));
			const FSubsonicParameterDescription* Found5 = FindParameter(Parameters, "Label");
			ASSERT_THAT(IsNotNull(Found5));
			ASSERT_THAT(AreEqual(FString(TEXT("Hello World")), Found5->Value));
			const FSubsonicParameterDescription* Found6 = FindParameter(Parameters, "Wave");
			ASSERT_THAT(IsNotNull(Found6));
			ASSERT_THAT(IsTrue(Found6->Value.Contains(Sound->GetName())));

			// The exported text reads back as the same value.
			const FSubsonicParameterDescription* Label = FindParameter(Parameters, "Label");
			ASSERT_THAT(IsNotNull(Label));
			const FString LabelText = Label->Value;
			const int32 TransactionCount = TransactionBuffer->GetUndoableTransactionCount();
			Subsystem->SetParameterValue(Collection, NAME_None, "Label", LabelText);
			const TOptional<FSubsonicParameterDescription> Described7 = DescribeParameter(*Subsystem, Collection, NAME_None, "Label");
			ASSERT_THAT(IsTrue(Described7.IsSet()));
			ASSERT_THAT(AreEqual(LabelText, Described7->Value));

			FString Error = CaptureError(*TestRunner, TEXT("'loud' is not a valid float for parameter 'Gain'"), [this, Collection]()
			{
				Subsystem->SetParameterValue(Collection, NAME_None, GainName, TEXT("loud"));
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("'loud' is not a valid float for parameter 'Gain'"))));

			Error = CaptureError(*TestRunner, TEXT("'x' was left over"), [this, Collection]()
			{
				Subsystem->SetParameterValue(Collection, NAME_None, GainName, TEXT("0.5 x"));
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("'x' was left over"))));
			const TOptional<FSubsonicParameterDescription> Described8 = DescribeParameter(*Subsystem, Collection, NAME_None, GainName);
			ASSERT_THAT(IsTrue(Described8.IsSet()));
			ASSERT_THAT(IsNear(0.75f, FCString::Atof(*Described8->Value), 0.001f));
			ASSERT_THAT(AreEqual(TransactionCount, TransactionBuffer->GetUndoableTransactionCount()));
		}

		TEST_METHOD(ParameterEditsRefuseMissingInheritedAndAudioObjectParameters)
		{
			using namespace EventCollectionEditorSubsystemParametersTestPrivate;

			USubsonicEventCollection* Parent = MakeCollection();
			AddTestParameter(*Subsystem, Parent, NAME_None, LevelName, EPropertyBagPropertyType::Float);
			Subsystem->AddEvent(Parent, StopEventName);
			Subsystem->AddAction(Parent, StopEventName, FSubsonicEventAction_GeneratorSourceStop::StaticStruct());
			Subsystem->SetActionAudioHandle(Parent, StopEventName, 0, TEXT("Parent_Source"));

			USubsonicEventCollection* Collection = MakeChild(*Parent);
			Subsystem->AddEvent(Collection, PlayEventName);
			Subsystem->AddAction(Collection, PlayEventName, FSubsonicEventAction_GeneratorSourceStop::StaticStruct());
			Subsystem->SetActionAudioHandle(Collection, PlayEventName, 0, SourceName.ToString());
			AddTestParameter(*Subsystem, Collection, NAME_None, GainName, EPropertyBagPropertyType::Float);

			struct FRefusedCase
			{
				FName EventName;
				FName Name;
				const TCHAR* Expected;
			};
			const TArray<FRefusedCase> Cases = {
				{ NAME_None, NAME_None, TEXT("Name must not be None") },
				{ NAME_None, "Missing", TEXT("has no parameter 'Missing'") },
				{ PlayEventName, GainName, TEXT("event 'Play' has no parameter 'Gain'") },
				{ NAME_None, LevelName, TEXT("call OverrideInheritedParameter to edit it") },
				{ NAME_None, SourceName, TEXT("'Source_01' is an audio object, not a parameter; name the audio objects actions use with SetActionAudioHandle") },
				{ NAME_None, "Parent_Source", TEXT("'Parent_Source' is an audio object") },
				{ StopEventName, GainName, TEXT("call OverrideInheritedEvent to edit it") },
				{ "Missing", GainName, TEXT("has no event 'Missing'") }
			};

			const TArray<TFunction<void(const FRefusedCase&)>> Calls = {
				[this, Collection](const FRefusedCase& Case) { RenameTestParameter(*Subsystem, Collection, Case.EventName, Case.Name, "Renamed"); },
				[this, Collection](const FRefusedCase& Case) { Subsystem->SetParameterType(Collection, Case.EventName, Case.Name, EPropertyBagPropertyType::Double); },
				[this, Collection](const FRefusedCase& Case) { Subsystem->SetParameterValue(Collection, Case.EventName, Case.Name, TEXT("1.0")); },
				[this, Collection](const FRefusedCase& Case) { Subsystem->SetParameterPublic(Collection, Case.EventName, Case.Name, true); },
				[this, Collection](const FRefusedCase& Case) { Subsystem->RemoveParameter(Collection, Case.EventName, Case.Name); }
			};

			const int32 TransactionCount = TransactionBuffer->GetUndoableTransactionCount();
			for (const TFunction<void(const FRefusedCase&)>& Call : Calls)
			{
				for (const FRefusedCase& Case : Cases)
				{
					const FString Error = CaptureError(*TestRunner, Case.Expected, [&Call, &Case]() { Call(Case); });
					ASSERT_THAT(IsTrue(Error.Contains(Case.Expected)));
				}
			}
			ASSERT_THAT(AreEqual(TransactionCount, TransactionBuffer->GetUndoableTransactionCount()));

			// Each refuses a null collection.
			const TArray<TFunction<void()>> NullCalls = {
				[this]() { RenameTestParameter(*Subsystem, nullptr, NAME_None, GainName, LevelName); },
				[this]() { Subsystem->SetParameterType(nullptr, NAME_None, GainName, EPropertyBagPropertyType::Double); },
				[this]() { Subsystem->SetParameterValue(nullptr, NAME_None, GainName, TEXT("1.0")); },
				[this]() { Subsystem->SetParameterPublic(nullptr, NAME_None, GainName, true); },
				[this]() { Subsystem->RemoveParameter(nullptr, NAME_None, GainName); }
			};
			for (const TFunction<void()>& Call : NullCalls)
			{
				const FString Error = CaptureError(*TestRunner, TEXT("Collection must not be null"), [&Call]() { Call(); });
				ASSERT_THAT(IsTrue(Error.Contains(TEXT("Collection must not be null"))));
			}
		}

		TEST_METHOD(RenameAndRetypeRefuseBadNamesAndTypes)
		{
			using namespace EventCollectionEditorSubsystemParametersTestPrivate;

			USubsonicEventCollection* Collection = MakeCollection();
			Subsystem->AddEvent(Collection, PlayEventName);
			AddTestParameter(*Subsystem, Collection, NAME_None, GainName, EPropertyBagPropertyType::Float);
			AddTestParameter(*Subsystem, Collection, NAME_None, LevelName, EPropertyBagPropertyType::Float);

			FString Error = CaptureError(*TestRunner, TEXT("NewName must not be None"), [this, Collection]() { RenameTestParameter(*Subsystem, Collection, NAME_None, GainName, NAME_None); });
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("NewName must not be None"))));

			Error = CaptureError(*TestRunner, TEXT("'A/B' holds characters"), [this, Collection]() { RenameTestParameter(*Subsystem, Collection, NAME_None, GainName, "A/B"); });
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("'A/B' holds characters"))));

			Error = CaptureError(*TestRunner, TEXT("already has a parameter 'Level'"), [this, Collection]() { RenameTestParameter(*Subsystem, Collection, NAME_None, GainName, LevelName); });
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("already has a parameter 'Level'"))));

			Error = CaptureError(*TestRunner, TEXT("'Play' is already an event"), [this, Collection]() { RenameTestParameter(*Subsystem, Collection, NAME_None, GainName, PlayEventName); });
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("'Play' is already an event"))));

			Error = CaptureError(*TestRunner, TEXT("doesn't offer Struct 'Vector' parameters"), [this, Collection]()
			{
				Subsystem->SetParameterType(Collection, NAME_None, GainName, EPropertyBagPropertyType::Struct, TBaseStructure<FVector>::Get());
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("doesn't offer Struct 'Vector' parameters"))));
			const TOptional<FSubsonicParameterDescription> Described9 = DescribeParameter(*Subsystem, Collection, NAME_None, GainName);
			ASSERT_THAT(IsTrue(Described9.IsSet()));
			ASSERT_THAT(IsTrue(Described9->Type == EPropertyBagPropertyType::Float));
		}

		TEST_METHOD(RenameRebindsBindingsInEveryEventAndInLoadedChildren)
		{
			using namespace EventCollectionEditorSubsystemParametersTestPrivate;

			USubsonicEventCollection* Collection = MakeCollection();
			AddTestParameter(*Subsystem, Collection, NAME_None, GainName, EPropertyBagPropertyType::Float, nullptr, true /* bIsPublic */);
			AddBoundStopEvent(*Subsystem, Collection, PlayEventName, GainName);
			AddBoundStopEvent(*Subsystem, Collection, StopEventName, GainName);

			USubsonicEventCollection* Child = MakeChild(*Collection);
			AddBoundStopEvent(*Subsystem, Child, "ChildStop", GainName);
			ASSERT_THAT(AreEqual(GainName, GetBinding(*Subsystem, Child, "ChildStop", 0, ReleaseTimeName)));

			RenameTestParameter(*Subsystem, Collection, NAME_None, GainName, LevelName);
			ASSERT_THAT(AreEqual(LevelName, GetBinding(*Subsystem, Collection, PlayEventName, 0, ReleaseTimeName)));
			ASSERT_THAT(AreEqual(LevelName, GetBinding(*Subsystem, Collection, StopEventName, 0, ReleaseTimeName)));
			ASSERT_THAT(AreEqual(LevelName, GetBinding(*Subsystem, Child, "ChildStop", 0, ReleaseTimeName)));
			const TOptional<FSubsonicParameterDescription> Described10 = DescribeParameter(*Subsystem, Collection, NAME_None, LevelName);
			ASSERT_THAT(IsTrue(Described10.IsSet()));
			ASSERT_THAT(IsTrue(Described10->bIsPublic));

			// Undo restores the parameter and every binding together, the child's included.
			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			ASSERT_THAT(IsTrue(DescribeParameter(*Subsystem, Collection, NAME_None, GainName).IsSet()));
			ASSERT_THAT(AreEqual(GainName, GetBinding(*Subsystem, Collection, PlayEventName, 0, ReleaseTimeName)));
			ASSERT_THAT(AreEqual(GainName, GetBinding(*Subsystem, Collection, StopEventName, 0, ReleaseTimeName)));
			ASSERT_THAT(AreEqual(GainName, GetBinding(*Subsystem, Child, "ChildStop", 0, ReleaseTimeName)));

			ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
			ASSERT_THAT(AreEqual(LevelName, GetBinding(*Subsystem, Collection, PlayEventName, 0, ReleaseTimeName)));
			ASSERT_THAT(AreEqual(LevelName, GetBinding(*Subsystem, Child, "ChildStop", 0, ReleaseTimeName)));
		}

		TEST_METHOD(RenameOfAnEventParameterRebindsOnlyTheBindingsThatReadIt)
		{
			using namespace EventCollectionEditorSubsystemParametersTestPrivate;

			// Play's binding reads Play's own Gain; Stop's reads the collection's.
			USubsonicEventCollection* Collection = MakeCollection();
			AddTestParameter(*Subsystem, Collection, NAME_None, GainName, EPropertyBagPropertyType::Float, nullptr, true /* bIsPublic */);
			Subsystem->AddEvent(Collection, PlayEventName);
			AddTestParameter(*Subsystem, Collection, PlayEventName, GainName, EPropertyBagPropertyType::Float, nullptr, true /* bIsPublic */);
			Subsystem->AddAction(Collection, PlayEventName, FSubsonicEventAction_GeneratorSourceStop::StaticStruct());
			Subsystem->BindActionProperty(Collection, PlayEventName, 0, ReleaseTimeName, GainName);
			AddBoundStopEvent(*Subsystem, Collection, StopEventName, GainName);

			RenameTestParameter(*Subsystem, Collection, PlayEventName, GainName, LevelName);
			ASSERT_THAT(AreEqual(LevelName, GetBinding(*Subsystem, Collection, PlayEventName, 0, ReleaseTimeName)));
			ASSERT_THAT(AreEqual(GainName, GetBinding(*Subsystem, Collection, StopEventName, 0, ReleaseTimeName)));

			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			ASSERT_THAT(AreEqual(GainName, GetBinding(*Subsystem, Collection, PlayEventName, 0, ReleaseTimeName)));
			ASSERT_THAT(IsTrue(DescribeParameter(*Subsystem, Collection, PlayEventName, GainName).IsSet()));
			ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
			ASSERT_THAT(AreEqual(LevelName, GetBinding(*Subsystem, Collection, PlayEventName, 0, ReleaseTimeName)));
			ASSERT_THAT(AreEqual(GainName, GetBinding(*Subsystem, Collection, StopEventName, 0, ReleaseTimeName)));
			ASSERT_THAT(IsTrue(DescribeParameter(*Subsystem, Collection, PlayEventName, LevelName).IsSet()));
			ASSERT_THAT(IsTrue(DescribeParameter(*Subsystem, Collection, NAME_None, GainName).IsSet()));
		}

		TEST_METHOD(RetypeKeepsTheContainerAsTheTypeDropDownDoes)
		{
			using namespace EventCollectionEditorSubsystemParametersTestPrivate;

			USubsonicEventCollection* Collection = MakeCollection();
			AddTestParameter(*Subsystem, Collection, NAME_None, GainName, EPropertyBagPropertyType::Float, nullptr, false, EPropertyBagContainerType::Array);
			Subsystem->SetParameterValue(Collection, NAME_None, GainName, TEXT("(1.5,2.5)"));

			// A new value type keeps the array, and the values that convert.
			Subsystem->SetParameterType(Collection, NAME_None, GainName, EPropertyBagPropertyType::Int32);
			TOptional<FSubsonicParameterDescription> Retyped = DescribeParameter(*Subsystem, Collection, NAME_None, GainName);
			ASSERT_THAT(IsTrue(Retyped.IsSet()));
			ASSERT_THAT(IsTrue(Retyped->Type == EPropertyBagPropertyType::Int32));
			ASSERT_THAT(IsTrue(Retyped->ContainerType == EPropertyBagContainerType::Array));

			// The same type and container change nothing.
			const int32 TransactionCount = TransactionBuffer->GetUndoableTransactionCount();
			Subsystem->SetParameterType(Collection, NAME_None, GainName, EPropertyBagPropertyType::Int32);
			Subsystem->SetParameterContainerType(Collection, NAME_None, GainName, EPropertyBagContainerType::Array);
			ASSERT_THAT(AreEqual(TransactionCount, TransactionBuffer->GetUndoableTransactionCount()));

			// A Set holds only objects.
			const FString Error = CaptureError(*TestRunner, TEXT("SetParameterContainerType: the Variables tab doesn't offer a Set of that type"), [this, Collection]()
			{
				Subsystem->SetParameterContainerType(Collection, NAME_None, GainName, EPropertyBagContainerType::Set);
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("a Set only Object or SoftObject"))));
			Subsystem->SetParameterContainerType(Collection, NAME_None, GainName, EPropertyBagContainerType::None);
			Retyped = DescribeParameter(*Subsystem, Collection, NAME_None, GainName);
			ASSERT_THAT(IsTrue(Retyped.IsSet()));
			ASSERT_THAT(IsTrue(Retyped->ContainerType == EPropertyBagContainerType::None));
			Subsystem->SetParameterContainerType(Collection, NAME_None, GainName, EPropertyBagContainerType::Array);

			// The sound container binds only whole, so a type the array can't hold makes it a single value.
			Subsystem->SetParameterType(Collection, NAME_None, GainName, EPropertyBagPropertyType::Struct, FSoundContainer::StaticStruct());
			Retyped = DescribeParameter(*Subsystem, Collection, NAME_None, GainName);
			ASSERT_THAT(IsTrue(Retyped.IsSet()));
			ASSERT_THAT(IsTrue(Retyped->Type == EPropertyBagPropertyType::Struct));
			ASSERT_THAT(IsTrue(Retyped->ContainerType == EPropertyBagContainerType::None));

			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			Retyped = DescribeParameter(*Subsystem, Collection, NAME_None, GainName);
			ASSERT_THAT(IsTrue(Retyped.IsSet()));
			ASSERT_THAT(IsTrue(Retyped->ContainerType == EPropertyBagContainerType::Array));
			ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
			Retyped = DescribeParameter(*Subsystem, Collection, NAME_None, GainName);
			ASSERT_THAT(IsTrue(Retyped.IsSet()));
			ASSERT_THAT(IsTrue(Retyped->ContainerType == EPropertyBagContainerType::None));
		}

		TEST_METHOD(AddParameterAddsTheArraysAndSetsTheTabOffers)
		{
			using namespace EventCollectionEditorSubsystemParametersTestPrivate;

			USubsonicEventCollection* Collection = MakeCollection();
			Subsystem->AddEvent(Collection, PlayEventName);
			const int32 TransactionCount = TransactionBuffer->GetUndoableTransactionCount();
			AddTestParameter(*Subsystem, Collection, NAME_None, GainName, EPropertyBagPropertyType::Float, nullptr, false, EPropertyBagContainerType::Array);
			AddTestParameter(*Subsystem, Collection, PlayEventName, "Waves", EPropertyBagPropertyType::Object, USoundWave::StaticClass(), false, EPropertyBagContainerType::Set);
			ASSERT_THAT(AreEqual(TransactionCount + 2, TransactionBuffer->GetUndoableTransactionCount()));

			TOptional<FSubsonicParameterDescription> Gains = DescribeParameter(*Subsystem, Collection, NAME_None, GainName);
			ASSERT_THAT(IsTrue(Gains.IsSet()));
			ASSERT_THAT(IsTrue(Gains->Type == EPropertyBagPropertyType::Float));
			ASSERT_THAT(IsTrue(Gains->ContainerType == EPropertyBagContainerType::Array));
			ASSERT_THAT(IsTrue(Gains->Value.IsEmpty()));
			const TOptional<FSubsonicParameterDescription> Waves = DescribeParameter(*Subsystem, Collection, PlayEventName, "Waves");
			ASSERT_THAT(IsTrue(Waves.IsSet()));
			ASSERT_THAT(IsTrue(Waves->ContainerType == EPropertyBagContainerType::Set));

			// Array values import from export text, and export the same way.
			Subsystem->SetParameterValue(Collection, NAME_None, GainName, TEXT("(1.0,2.0)"));
			Gains = DescribeParameter(*Subsystem, Collection, NAME_None, GainName);
			ASSERT_THAT(IsTrue(Gains.IsSet()));
			ASSERT_THAT(AreEqual(FString(TEXT("(1.000000,2.000000)")), Gains->Value));
			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			Gains = DescribeParameter(*Subsystem, Collection, NAME_None, GainName);
			ASSERT_THAT(IsTrue(Gains.IsSet()));
			ASSERT_THAT(IsTrue(Gains->Value.IsEmpty()));
			ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));

			FString Error = CaptureError(*TestRunner, TEXT("is not a valid TArray<float> for parameter 'Gain'"), [this, Collection]()
			{
				Subsystem->SetParameterValue(Collection, NAME_None, GainName, TEXT("(1.0,loud)"));
			});
			ASSERT_THAT(IsFalse(Error.IsEmpty()));

			struct FRefusedCase
			{
				EPropertyBagPropertyType Type;
				UObject* TypeObject;
				EPropertyBagContainerType ContainerType;
				const TCHAR* Expected;
			};
			const TArray<FRefusedCase> Cases = {
				{ EPropertyBagPropertyType::Float, nullptr, EPropertyBagContainerType::Set, TEXT("AddParameter: the Variables tab doesn't offer a Set of that type") },
				{ EPropertyBagPropertyType::Struct, FSoundContainer::StaticStruct(), EPropertyBagContainerType::Array, TEXT("AddParameter: the Variables tab doesn't offer a Array of that type") },
				{ EPropertyBagPropertyType::Float, nullptr, EPropertyBagContainerType::Map, TEXT("AddParameter: the Variables tab doesn't offer a Map of that type") },
				{ EPropertyBagPropertyType::Float, nullptr, static_cast<EPropertyBagContainerType>(200), TEXT("AddParameter: ContainerType must be None, Array or Set") }
			};
			for (const FRefusedCase& Case : Cases)
			{
				Error = CaptureError(*TestRunner, Case.Expected, [this, Collection, &Case]()
				{
					AddTestParameter(*Subsystem, Collection, NAME_None, LevelName, Case.Type, Case.TypeObject, false, Case.ContainerType);
				});
				ASSERT_THAT(IsTrue(Error.Contains(Case.Expected)));
			}
			ASSERT_THAT(IsFalse(DescribeParameter(*Subsystem, Collection, NAME_None, LevelName).IsSet()));
		}

		TEST_METHOD(OverrideOfAnInheritedArrayCopiesItsValueAsTheTabsButtonDoes)
		{
			using namespace EventCollectionEditorSubsystemParametersTestPrivate;

			USubsonicEventCollection* Parent = MakeCollection();
			AddTestParameter(*Subsystem, Parent, NAME_None, GainName, EPropertyBagPropertyType::Float, nullptr, true /* bIsPublic */, EPropertyBagContainerType::Array);
			Subsystem->SetParameterValue(Parent, NAME_None, GainName, TEXT("(1.0,2.0,3.0)"));
			const TOptional<FSubsonicParameterDescription> Inherited = DescribeParameter(*Subsystem, Parent, NAME_None, GainName);
			ASSERT_THAT(IsTrue(Inherited.IsSet()));

			USubsonicEventCollection* Scripted = MakeChild(*Parent);
			const TArray<FSubsonicRemovedBinding> Removed = Subsystem->OverrideInheritedParameter(Scripted, GainName);
			ASSERT_THAT(IsTrue(Removed.IsEmpty()));
			const TOptional<FSubsonicParameterDescription> Override = DescribeParameter(*Subsystem, Scripted, NAME_None, GainName);
			ASSERT_THAT(IsTrue(Override.IsSet()));
			ASSERT_THAT(IsFalse(Override->bIsInherited));
			ASSERT_THAT(IsTrue(Override->ContainerType == EPropertyBagContainerType::Array));
			ASSERT_THAT(AreEqual(Inherited->Value, Override->Value));
			ASSERT_THAT(AreEqual(FString(TEXT("(1.000000,2.000000,3.000000)")), Override->Value));

			// The Variables tab's override button runs the same shared edit.
			USubsonicEventCollection* Edited = MakeChild(*Parent);
			{
				FScopedTransaction Transaction(INVTEXT("Override"));
				Edited->Modify();
				EventCollectionEdits::OverrideInheritedParameter(Edited->GetMutableDefinition(), GainName);
			}
			const TOptional<FSubsonicParameterDescription> TabOverride = DescribeParameter(*Subsystem, Edited, NAME_None, GainName);
			ASSERT_THAT(IsTrue(TabOverride.IsSet()));
			ASSERT_THAT(IsFalse(TabOverride->bIsInherited));
			ASSERT_THAT(AreEqual(Inherited->Value, TabOverride->Value));

			// The tab's undo comes first.
			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			const TOptional<FSubsonicParameterDescription> Reverted = DescribeParameter(*Subsystem, Scripted, NAME_None, GainName);
			ASSERT_THAT(IsTrue(Reverted.IsSet()));
			ASSERT_THAT(IsTrue(Reverted->bIsInherited));
			ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
			const TOptional<FSubsonicParameterDescription> Redone = DescribeParameter(*Subsystem, Scripted, NAME_None, GainName);
			ASSERT_THAT(IsTrue(Redone.IsSet()));
			ASSERT_THAT(AreEqual(Inherited->Value, Redone->Value));
		}

		TEST_METHOD(SetParametersImportOverrideAndCheckTheirAssets)
		{
			using namespace EventCollectionEditorSubsystemParametersTestPrivate;

			const FString AssetName = FString::Printf(TEXT("SSC_Test_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Short));
			const FString HiddenFolder = FString(TestFolder) + TEXT("_SetHidden");
			UPackage* WavePackage = CreatePackage(*(FString(TestFolder) / AssetName));
			USoundWave* Wave = NewObject<USoundWave>(WavePackage, *AssetName, RF_Public | RF_Standalone);
			UPackage* HiddenPackage = CreatePackage(*(HiddenFolder / AssetName));
			USoundWave* HiddenWave = NewObject<USoundWave>(HiddenPackage, *AssetName, RF_Public | RF_Standalone);
			IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
			ON_SCOPE_EXIT
			{
				AssetTools.GetFolderPermissionList()->UnregisterOwner(PermissionOwner);
				ObjectTools::DeleteObjectsUnchecked({ Wave, HiddenWave });
			};

			const FName WavesName = "Waves";
			USubsonicEventCollection* Parent = MakeCollection();
			AddTestParameter(*Subsystem, Parent, NAME_None, WavesName, EPropertyBagPropertyType::Object, USoundWave::StaticClass(), true /* bIsPublic */, EPropertyBagContainerType::Set);
			Subsystem->SetParameterValue(Parent, NAME_None, WavesName, FString::Printf(TEXT("(\"%s\")"), *Wave->GetPathName()));
			const TOptional<FSubsonicParameterDescription> Inherited = DescribeParameter(*Subsystem, Parent, NAME_None, WavesName);
			ASSERT_THAT(IsTrue(Inherited.IsSet()));
			ASSERT_THAT(IsTrue(Inherited->ContainerType == EPropertyBagContainerType::Set));
			ASSERT_THAT(IsTrue(Inherited->Value.Contains(Wave->GetName())));

			// A set naming a wave the user can't see is refused.
			AssetTools.GetFolderPermissionList()->AddDenyListItem(PermissionOwner, HiddenFolder);
			const FString Error = CaptureError(*TestRunner, TEXT("is not accessible"), [this, Parent, Wave, HiddenWave]()
			{
				Subsystem->SetParameterValue(Parent, NAME_None, "Waves", FString::Printf(TEXT("(\"%s\",\"%s\")"), *Wave->GetPathName(), *HiddenWave->GetPathName()));
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("SetParameterValue"))));
			const TOptional<FSubsonicParameterDescription> Kept = DescribeParameter(*Subsystem, Parent, NAME_None, WavesName);
			ASSERT_THAT(IsTrue(Kept.IsSet()));
			ASSERT_THAT(AreEqual(Inherited->Value, Kept->Value));

			// An override copies the set's value, through the script and through the tab's override button.
			USubsonicEventCollection* Scripted = MakeChild(*Parent);
			Subsystem->OverrideInheritedParameter(Scripted, WavesName);
			const TOptional<FSubsonicParameterDescription> Override = DescribeParameter(*Subsystem, Scripted, NAME_None, WavesName);
			ASSERT_THAT(IsTrue(Override.IsSet()));
			ASSERT_THAT(IsFalse(Override->bIsInherited));
			ASSERT_THAT(IsTrue(Override->ContainerType == EPropertyBagContainerType::Set));
			ASSERT_THAT(AreEqual(Inherited->Value, Override->Value));

			USubsonicEventCollection* Edited = MakeChild(*Parent);
			{
				FScopedTransaction Transaction(INVTEXT("Override"));
				Edited->Modify();
				EventCollectionEdits::OverrideInheritedParameter(Edited->GetMutableDefinition(), WavesName);
			}
			const TOptional<FSubsonicParameterDescription> TabOverride = DescribeParameter(*Subsystem, Edited, NAME_None, WavesName);
			ASSERT_THAT(IsTrue(TabOverride.IsSet()));
			ASSERT_THAT(AreEqual(Inherited->Value, TabOverride->Value));
		}

		TEST_METHOD(OverrideReturnsTheBindingsItsEditRemoves)
		{
			using namespace EventCollectionEditorSubsystemParametersTestPrivate;

			USubsonicEventCollection* Parent = MakeCollection();
			AddTestParameter(*Subsystem, Parent, NAME_None, GainName, EPropertyBagPropertyType::Float, nullptr, true /* bIsPublic */);
			USubsonicEventCollection* Child = MakeChild(*Parent);
			AddBoundStopEvent(*Subsystem, Child, PlayEventName, GainName);

			// A binding no parameter drives, as one an edit outside the editor leaves, goes with the override's edit.
			const Core::FActionHandle ActionHandle { .Event = { .Collection = Child->GetHandle(), .EventName = PlayEventName }, .Index = 0 };
			Core::FSubsonicEventActionDefinition* ActionDefinition = Child->GetMutableDefinition().FindMutableAction(ActionHandle);
			ASSERT_THAT(IsNotNull(ActionDefinition));
			Core::FSubsonicEventActionBase* Action = ActionDefinition->GetMutableActionBase();
			ASSERT_THAT(IsNotNull(Action));
			Action->AddPropertyBinding("Missing", "NoSuchProperty");

			ExpectRemovedBindingWarnings(*TestRunner, 1);
			const TArray<FSubsonicRemovedBinding> Removed = Subsystem->OverrideInheritedParameter(Child, GainName);
			ASSERT_THAT(AreEqual(1, Removed.Num()));
			ASSERT_THAT(IsTrue(Removed[0].Collection == Child));
			ASSERT_THAT(AreEqual(PlayEventName, Removed[0].EventName));
			ASSERT_THAT(AreEqual(FName("Missing"), Removed[0].ParameterName));
			ASSERT_THAT(AreEqual(GainName, GetBinding(*Subsystem, Child, PlayEventName, 0, ReleaseTimeName)));

			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			const TOptional<FSubsonicParameterDescription> Undone = DescribeParameter(*Subsystem, Child, NAME_None, GainName);
			ASSERT_THAT(IsTrue(Undone.IsSet()));
			ASSERT_THAT(IsTrue(Undone->bIsInherited));
			ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
			const TOptional<FSubsonicParameterDescription> Redone = DescribeParameter(*Subsystem, Child, NAME_None, GainName);
			ASSERT_THAT(IsTrue(Redone.IsSet()));
			ASSERT_THAT(IsFalse(Redone->bIsInherited));
		}

		TEST_METHOD(RetypeRemovesOnlyTheBindingsItBreaksAndReturnsThem)
		{
			using namespace EventCollectionEditorSubsystemParametersTestPrivate;

			USubsonicEventCollection* Collection = MakeCollection();
			AddTestParameter(*Subsystem, Collection, NAME_None, GainName, EPropertyBagPropertyType::Float, nullptr, true /* bIsPublic */);
			AddTestParameter(*Subsystem, Collection, NAME_None, LevelName, EPropertyBagPropertyType::Float, nullptr, true /* bIsPublic */);
			AddBoundStopEvent(*Subsystem, Collection, PlayEventName, GainName);
			AddBoundStopEvent(*Subsystem, Collection, StopEventName, LevelName);

			USubsonicEventCollection* Child = MakeChild(*Collection);
			AddBoundStopEvent(*Subsystem, Child, "ChildStop", GainName);

			// A float property takes a double, so nothing breaks.
			TArray<FSubsonicRemovedBinding> Removed = Subsystem->SetParameterType(Collection, NAME_None, GainName, EPropertyBagPropertyType::Double);
			ASSERT_THAT(IsTrue(Removed.IsEmpty()));
			ASSERT_THAT(AreEqual(GainName, GetBinding(*Subsystem, Collection, PlayEventName, 0, ReleaseTimeName)));

			ExpectRemovedBindingWarnings(*TestRunner, 2);
			Removed = Subsystem->SetParameterType(Collection, NAME_None, GainName, EPropertyBagPropertyType::Bool);
			ASSERT_THAT(AreEqual(2, Removed.Num()));
			const FSubsonicRemovedBinding* Own = Removed.FindByPredicate([Collection](const FSubsonicRemovedBinding& Binding) { return Binding.Collection == Collection; });
			const FSubsonicRemovedBinding* Childs = Removed.FindByPredicate([Child](const FSubsonicRemovedBinding& Binding) { return Binding.Collection == Child; });
			ASSERT_THAT(IsNotNull(Own));
			ASSERT_THAT(IsNotNull(Childs));
			ASSERT_THAT(AreEqual(PlayEventName, Own->EventName));
			ASSERT_THAT(AreEqual(0, Own->ActionIndex));
			ASSERT_THAT(AreEqual(ReleaseTimeName, Own->PropertyPath));
			ASSERT_THAT(AreEqual(GainName, Own->ParameterName));
			ASSERT_THAT(AreEqual(FName("ChildStop"), Childs->EventName));

			ASSERT_THAT(IsTrue(GetBinding(*Subsystem, Collection, PlayEventName, 0, ReleaseTimeName).IsNone()));
			ASSERT_THAT(IsTrue(GetBinding(*Subsystem, Child, "ChildStop", 0, ReleaseTimeName).IsNone()));
			ASSERT_THAT(AreEqual(LevelName, GetBinding(*Subsystem, Collection, StopEventName, 0, ReleaseTimeName)));

			// Undo restores the type with the bindings it broke.
			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			const TOptional<FSubsonicParameterDescription> Described11 = DescribeParameter(*Subsystem, Collection, NAME_None, GainName);
			ASSERT_THAT(IsTrue(Described11.IsSet()));
			ASSERT_THAT(IsTrue(Described11->Type == EPropertyBagPropertyType::Double));
			ASSERT_THAT(AreEqual(GainName, GetBinding(*Subsystem, Collection, PlayEventName, 0, ReleaseTimeName)));
			ASSERT_THAT(AreEqual(GainName, GetBinding(*Subsystem, Child, "ChildStop", 0, ReleaseTimeName)));

			ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
			ASSERT_THAT(IsTrue(GetBinding(*Subsystem, Collection, PlayEventName, 0, ReleaseTimeName).IsNone()));
		}

		TEST_METHOD(RemoveReportsAndDropsTheBindingsThatNamedTheParameter)
		{
			using namespace EventCollectionEditorSubsystemParametersTestPrivate;

			USubsonicEventCollection* Collection = MakeCollection();
			AddTestParameter(*Subsystem, Collection, NAME_None, GainName, EPropertyBagPropertyType::Float, nullptr, true /* bIsPublic */);
			Subsystem->SetParameterValue(Collection, NAME_None, GainName, TEXT("0.5"));
			AddBoundStopEvent(*Subsystem, Collection, PlayEventName, GainName);
			AddBoundStopEvent(*Subsystem, Collection, StopEventName, GainName);

			ExpectRemovedBindingWarnings(*TestRunner, 2);
			const TArray<FSubsonicRemovedBinding> Removed = Subsystem->RemoveParameter(Collection, NAME_None, GainName);
			ASSERT_THAT(AreEqual(2, Removed.Num()));
			for (const FSubsonicRemovedBinding& Binding : Removed)
			{
				ASSERT_THAT(AreEqual(GainName, Binding.ParameterName));
				ASSERT_THAT(AreEqual(ReleaseTimeName, Binding.PropertyPath));
			}
			ASSERT_THAT(IsTrue(GetBinding(*Subsystem, Collection, PlayEventName, 0, ReleaseTimeName).IsNone()));
			ASSERT_THAT(IsTrue(GetBinding(*Subsystem, Collection, StopEventName, 0, ReleaseTimeName).IsNone()));

			// Undo restores the parameter with its access, value and bindings together.
			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			const TOptional<FSubsonicParameterDescription> Restored = DescribeParameter(*Subsystem, Collection, NAME_None, GainName);
			ASSERT_THAT(IsTrue(Restored.IsSet()));
			ASSERT_THAT(IsTrue(Restored->bIsPublic));
			ASSERT_THAT(IsNear(0.5f, FCString::Atof(*Restored->Value), 0.001f));
			ASSERT_THAT(AreEqual(GainName, GetBinding(*Subsystem, Collection, PlayEventName, 0, ReleaseTimeName)));
			ASSERT_THAT(AreEqual(GainName, GetBinding(*Subsystem, Collection, StopEventName, 0, ReleaseTimeName)));

			// Redo drops them again; a parameter removed and added again doesn't take the old one's access.
			ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
			ASSERT_THAT(IsTrue(GetBinding(*Subsystem, Collection, PlayEventName, 0, ReleaseTimeName).IsNone()));
			ASSERT_THAT(IsTrue(GetBinding(*Subsystem, Collection, StopEventName, 0, ReleaseTimeName).IsNone()));
			AddTestParameter(*Subsystem, Collection, NAME_None, GainName, EPropertyBagPropertyType::Float);
			const TOptional<FSubsonicParameterDescription> Described12 = DescribeParameter(*Subsystem, Collection, NAME_None, GainName);
			ASSERT_THAT(IsTrue(Described12.IsSet()));
			ASSERT_THAT(IsFalse(Described12->bIsPublic));
		}

		TEST_METHOD(RemovingAnOverrideKeepsTheBindingsTheInheritedParameterDrives)
		{
			using namespace EventCollectionEditorSubsystemParametersTestPrivate;

			USubsonicEventCollection* Parent = MakeCollection();
			AddTestParameter(*Subsystem, Parent, NAME_None, GainName, EPropertyBagPropertyType::Float, nullptr, true /* bIsPublic */);
			USubsonicEventCollection* Child = MakeChild(*Parent);
			AddTestParameter(*Subsystem, Child, NAME_None, GainName, EPropertyBagPropertyType::Float, nullptr, true /* bIsPublic */);
			AddBoundStopEvent(*Subsystem, Child, PlayEventName, GainName);

			const TArray<FSubsonicRemovedBinding> Removed = Subsystem->RemoveParameter(Child, NAME_None, GainName);
			ASSERT_THAT(IsTrue(Removed.IsEmpty()));
			ASSERT_THAT(AreEqual(GainName, GetBinding(*Subsystem, Child, PlayEventName, 0, ReleaseTimeName)));
			const TOptional<FSubsonicParameterDescription> Described13 = DescribeParameter(*Subsystem, Child, NAME_None, GainName);
			ASSERT_THAT(IsTrue(Described13.IsSet()));
			ASSERT_THAT(IsTrue(Described13->bIsInherited));
		}
		TEST_METHOD(ParameterEditsWorkOnEveryTypeAtBothScopes)
		{
			using namespace EventCollectionEditorSubsystemParametersTestPrivate;

			USoundWave* Sound = NewObject<USoundWave>(GetTransientPackage());
			struct FTypeCase
			{
				FName Name;
				EPropertyBagPropertyType Type;
				UObject* TypeObject;
				FString Value;
				FString ExpectedText;
				EPropertyBagPropertyType Retype;
			};
			const TArray<FTypeCase> Cases = {
				{ "Count", EPropertyBagPropertyType::Int32, nullptr, TEXT("3"), TEXT("3"), EPropertyBagPropertyType::Float },
				{ "Fine", EPropertyBagPropertyType::Double, nullptr, TEXT("0.5"), TEXT("0.5"), EPropertyBagPropertyType::Float },
				{ "On", EPropertyBagPropertyType::Bool, nullptr, TEXT("True"), TEXT("True"), EPropertyBagPropertyType::Int32 },
				{ "Label", EPropertyBagPropertyType::String, nullptr, TEXT("Hit"), TEXT("Hit"), EPropertyBagPropertyType::Bool },
				{ "Wave", EPropertyBagPropertyType::Object, USoundWave::StaticClass(), Sound->GetPathName(), Sound->GetName(), EPropertyBagPropertyType::SoftObject },
				{ "SoftWave", EPropertyBagPropertyType::SoftObject, USoundWave::StaticClass(), Sound->GetPathName(), Sound->GetName(), EPropertyBagPropertyType::Object },
				{ "WaveClass", EPropertyBagPropertyType::Class, USoundWave::StaticClass(), USoundWave::StaticClass()->GetPathName(), TEXT("SoundWave"), EPropertyBagPropertyType::SoftClass },
				{ "SoftWaveClass", EPropertyBagPropertyType::SoftClass, USoundWave::StaticClass(), USoundWave::StaticClass()->GetPathName(), TEXT("SoundWave"), EPropertyBagPropertyType::Class },
				{ "Sounds", EPropertyBagPropertyType::Struct, FSoundContainer::StaticStruct(), TEXT("(PlaybackMode=Loop)"), TEXT("PlaybackMode=Loop"), EPropertyBagPropertyType::Bool }
			};

			USubsonicEventCollection* Collection = MakeCollection();
			Subsystem->AddEvent(Collection, PlayEventName);
			for (const FName EventName : { FName(), PlayEventName })
			{
				for (const FTypeCase& Case : Cases)
				{
					AddTestParameter(*Subsystem, Collection, EventName, Case.Name, Case.Type, Case.TypeObject);
					Subsystem->SetParameterValue(Collection, EventName, Case.Name, Case.Value);
					const TOptional<FSubsonicParameterDescription> Added = DescribeParameter(*Subsystem, Collection, EventName, Case.Name);
					ASSERT_THAT(IsTrue(Added.IsSet()));
					ASSERT_THAT(IsTrue(Added->Value.Contains(Case.ExpectedText)));

					const FName Renamed(*(Case.Name.ToString() + TEXT("_Renamed")));
					RenameTestParameter(*Subsystem, Collection, EventName, Case.Name, Renamed);
					Subsystem->SetParameterPublic(Collection, EventName, Renamed, true);
					Subsystem->SetParameterType(Collection, EventName, Renamed, Case.Retype, IsObjectCase(Case.Retype) ? Case.TypeObject : nullptr);
					const TOptional<FSubsonicParameterDescription> Edited = DescribeParameter(*Subsystem, Collection, EventName, Renamed);
					ASSERT_THAT(IsTrue(Edited.IsSet()));
					ASSERT_THAT(IsTrue(Edited->bIsPublic));
					ASSERT_THAT(IsTrue(Edited->Type == Case.Retype));

					Subsystem->RemoveParameter(Collection, EventName, Renamed);
					ASSERT_THAT(IsFalse(DescribeParameter(*Subsystem, Collection, EventName, Renamed).IsSet()));
				}
			}
		}

		TEST_METHOD(OverrideInheritedParameterCopiesItsTypeValueAndAccess)
		{
			using namespace EventCollectionEditorSubsystemParametersTestPrivate;

			USubsonicEventCollection* Parent = MakeCollection();
			AddTestParameter(*Subsystem, Parent, NAME_None, GainName, EPropertyBagPropertyType::Double, nullptr, true /* bIsPublic */);
			Subsystem->SetParameterValue(Parent, NAME_None, GainName, TEXT("0.5"));
			Subsystem->AddEvent(Parent, StopEventName);
			Subsystem->AddAction(Parent, StopEventName, FSubsonicEventAction_GeneratorSourceStop::StaticStruct());
			Subsystem->SetActionAudioHandle(Parent, StopEventName, 0, SourceName.ToString());

			USubsonicEventCollection* Child = MakeChild(*Parent);
			AddBoundStopEvent(*Subsystem, Child, PlayEventName, GainName);
			AddTestParameter(*Subsystem, Child, NAME_None, LevelName, EPropertyBagPropertyType::Float);

			const int32 TransactionCount = TransactionBuffer->GetUndoableTransactionCount();
			Subsystem->OverrideInheritedParameter(Child, GainName);
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer->GetUndoableTransactionCount()));
			const TOptional<FSubsonicParameterDescription> Override = DescribeParameter(*Subsystem, Child, NAME_None, GainName);
			ASSERT_THAT(IsTrue(Override.IsSet()));
			ASSERT_THAT(IsFalse(Override->bIsInherited));
			ASSERT_THAT(IsTrue(Override->bIsPublic));
			ASSERT_THAT(IsTrue(Override->Type == EPropertyBagPropertyType::Double));
			ASSERT_THAT(IsNear(0.5f, FCString::Atof(*Override->Value), 0.001f));
			ASSERT_THAT(AreEqual(GainName, GetBinding(*Subsystem, Child, PlayEventName, 0, ReleaseTimeName)));

			// The override is local now, so the other parameter functions edit it.
			Subsystem->SetParameterValue(Child, NAME_None, GainName, TEXT("0.25"));
			const TOptional<FSubsonicParameterDescription> Inherited = DescribeParameter(*Subsystem, Parent, NAME_None, GainName);
			ASSERT_THAT(IsTrue(Inherited.IsSet()));
			ASSERT_THAT(IsNear(0.5f, FCString::Atof(*Inherited->Value), 0.001f));

			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			const TOptional<FSubsonicParameterDescription> Reverted = DescribeParameter(*Subsystem, Child, NAME_None, GainName);
			ASSERT_THAT(IsTrue(Reverted.IsSet()));
			ASSERT_THAT(IsTrue(Reverted->bIsInherited));
			ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
			const TOptional<FSubsonicParameterDescription> Redone = DescribeParameter(*Subsystem, Child, NAME_None, GainName);
			ASSERT_THAT(IsTrue(Redone.IsSet()));
			ASSERT_THAT(IsFalse(Redone->bIsInherited));

			struct FRefusedCase
			{
				FName Name;
				const TCHAR* Expected;
			};
			const TArray<FRefusedCase> Cases = {
				{ NAME_None, TEXT("Name must not be None") },
				{ GainName, TEXT("has its own parameter 'Gain' already") },
				{ "Missing", TEXT("inherits no parameter 'Missing'; add one with AddParameter") },
				{ SourceName, TEXT("'Source_01' is an audio object, not a parameter") },
				{ "Child_Source", TEXT("'Child_Source' is an audio object, not a parameter") }
			};
			Subsystem->SetActionAudioHandle(Child, PlayEventName, 0, TEXT("Child_Source"));
			for (const FRefusedCase& Case : Cases)
			{
				const FString Error = CaptureError(*TestRunner, Case.Expected, [this, Child, &Case]() { Subsystem->OverrideInheritedParameter(Child, Case.Name); });
				ASSERT_THAT(IsTrue(Error.Contains(Case.Expected)));
			}

			const FString Error = CaptureError(*TestRunner, TEXT("Collection must not be null"), [this]() { Subsystem->OverrideInheritedParameter(nullptr, GainName); });
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("Collection must not be null"))));
		}

		TEST_METHOD(EditsThatHideAnInheritedParameterDropTheBindingsItDrove)
		{
			using namespace EventCollectionEditorSubsystemParametersTestPrivate;

			// The child's binding reads the parent's public Float, past the child's private Bool of its name.
			USubsonicEventCollection* Parent = MakeCollection();
			AddTestParameter(*Subsystem, Parent, NAME_None, GainName, EPropertyBagPropertyType::Float, nullptr, true /* bIsPublic */);
			USubsonicEventCollection* Child = MakeChild(*Parent);
			AddBoundStopEvent(*Subsystem, Child, PlayEventName, GainName);
			AddTestParameter(*Subsystem, Child, NAME_None, GainName, EPropertyBagPropertyType::Bool);
			ASSERT_THAT(AreEqual(GainName, GetBinding(*Subsystem, Child, PlayEventName, 0, ReleaseTimeName)));

			// One here, then the child's own and the grandchild's below.
			ExpectRemovedBindingWarnings(*TestRunner, 3);
			const TArray<FSubsonicRemovedBinding> Removed = Subsystem->SetParameterPublic(Child, NAME_None, GainName, true);
			ASSERT_THAT(AreEqual(1, Removed.Num()));
			ASSERT_THAT(IsTrue(Removed[0].Collection == Child));
			ASSERT_THAT(AreEqual(PlayEventName, Removed[0].EventName));
			ASSERT_THAT(IsTrue(GetBinding(*Subsystem, Child, PlayEventName, 0, ReleaseTimeName).IsNone()));
			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			ASSERT_THAT(AreEqual(GainName, GetBinding(*Subsystem, Child, PlayEventName, 0, ReleaseTimeName)));
			ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
			ASSERT_THAT(IsTrue(GetBinding(*Subsystem, Child, PlayEventName, 0, ReleaseTimeName).IsNone()));
			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));

			// Adding a public parameter in the parent's place does the same, from the parent's side: a grandchild reads it.
			Subsystem->RemoveParameter(Child, NAME_None, GainName);
			USubsonicEventCollection* Grandchild = MakeChild(*Child);
			AddBoundStopEvent(*Subsystem, Grandchild, "GrandchildPlay", GainName);
			ASSERT_THAT(AreEqual(GainName, GetBinding(*Subsystem, Grandchild, "GrandchildPlay", 0, ReleaseTimeName)));
			TArray<FSubsonicRemovedBinding> AddRemoved;
			Subsystem->AddParameter(Child, NAME_None, GainName, EPropertyBagPropertyType::Bool, AddRemoved, nullptr, true /* bIsPublic */);
			ASSERT_THAT(AreEqual(2, AddRemoved.Num()));
			ASSERT_THAT(IsNotNull(AddRemoved.FindByPredicate([Child](const FSubsonicRemovedBinding& Binding) { return Binding.Collection == Child; })));
			ASSERT_THAT(IsNotNull(AddRemoved.FindByPredicate([Grandchild](const FSubsonicRemovedBinding& Binding) { return Binding.Collection == Grandchild; })));
			ASSERT_THAT(IsTrue(GetBinding(*Subsystem, Child, PlayEventName, 0, ReleaseTimeName).IsNone()));
			ASSERT_THAT(IsTrue(GetBinding(*Subsystem, Grandchild, "GrandchildPlay", 0, ReleaseTimeName).IsNone()));
			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			ASSERT_THAT(AreEqual(GainName, GetBinding(*Subsystem, Grandchild, "GrandchildPlay", 0, ReleaseTimeName)));
			ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
			ASSERT_THAT(IsTrue(GetBinding(*Subsystem, Grandchild, "GrandchildPlay", 0, ReleaseTimeName).IsNone()));
		}

		TEST_METHOD(RenameRefusesANameAMovedBindingCouldReadInstead)
		{
			using namespace EventCollectionEditorSubsystemParametersTestPrivate;

			// Play's binding reads its private Gain; the collection's public Level would come first under the name Level.
			USubsonicEventCollection* Parent = MakeCollection();
			AddTestParameter(*Subsystem, Parent, NAME_None, "Inherited", EPropertyBagPropertyType::Float, nullptr, true /* bIsPublic */);
			USubsonicEventCollection* Collection = MakeChild(*Parent);
			AddTestParameter(*Subsystem, Collection, NAME_None, LevelName, EPropertyBagPropertyType::Float, nullptr, true /* bIsPublic */);
			Subsystem->AddEvent(Collection, PlayEventName);
			AddTestParameter(*Subsystem, Collection, PlayEventName, GainName, EPropertyBagPropertyType::Float);
			Subsystem->AddAction(Collection, PlayEventName, FSubsonicEventAction_GeneratorSourceStop::StaticStruct());
			Subsystem->BindActionProperty(Collection, PlayEventName, 0, ReleaseTimeName, GainName);
			AddTestParameter(*Subsystem, Collection, NAME_None, "Fade", EPropertyBagPropertyType::Float, nullptr, true /* bIsPublic */);
			AddBoundStopEvent(*Subsystem, Collection, StopEventName, "Fade");

			const int32 TransactionCount = TransactionBuffer->GetUndoableTransactionCount();
			FString Error = CaptureError(*TestRunner, TEXT("already has a parameter 'Level', which the binding of 'ReleaseTime' in event 'Play'"), [this, Collection]()
			{
				RenameTestParameter(*Subsystem, Collection, PlayEventName, GainName, LevelName);
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("already has a parameter 'Level', which the binding of 'ReleaseTime' in event 'Play'"))));

			// A collection parameter bound in Stop can't take the name of a parent's parameter either.
			Error = CaptureError(*TestRunner, TEXT("already has a parameter 'Inherited', which the binding of 'ReleaseTime' in event 'Stop'"), [this, Collection]()
			{
				RenameTestParameter(*Subsystem, Collection, NAME_None, "Fade", "Inherited");
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("already has a parameter 'Inherited', which the binding of 'ReleaseTime' in event 'Stop'"))));
			ASSERT_THAT(AreEqual(TransactionCount, TransactionBuffer->GetUndoableTransactionCount()));
			ASSERT_THAT(AreEqual(GainName, GetBinding(*Subsystem, Collection, PlayEventName, 0, ReleaseTimeName)));
			ASSERT_THAT(AreEqual(FName("Fade"), GetBinding(*Subsystem, Collection, StopEventName, 0, ReleaseTimeName)));

			// With no binding to move, a parameter may take an inherited parameter's name, which it then hides.
			AddTestParameter(*Subsystem, Collection, NAME_None, "Unbound", EPropertyBagPropertyType::Float);
			ASSERT_THAT(AreEqual(FName("Inherited"), RenameTestParameter(*Subsystem, Collection, NAME_None, "Unbound", "Inherited")));
			const TOptional<FSubsonicParameterDescription> Hiding = DescribeParameter(*Subsystem, Collection, NAME_None, "Inherited");
			ASSERT_THAT(IsTrue(Hiding.IsSet()));
			ASSERT_THAT(IsFalse(Hiding->bIsInherited));
		}

		TEST_METHOD(RenameToAnInheritedNameRemovesABindingThePublicRenamedParameterHides)
		{
			using namespace EventCollectionEditorSubsystemParametersTestPrivate;

			// Stop's binding reads the parent's public float; the renamed public string hides it and can't drive the binding.
			USubsonicEventCollection* Parent = MakeCollection();
			AddTestParameter(*Subsystem, Parent, NAME_None, "Inherited", EPropertyBagPropertyType::Float, nullptr, true /* bIsPublic */);
			USubsonicEventCollection* Collection = MakeChild(*Parent);
			AddBoundStopEvent(*Subsystem, Collection, StopEventName, "Inherited");
			AddTestParameter(*Subsystem, Collection, NAME_None, "Label", EPropertyBagPropertyType::String, nullptr, true /* bIsPublic */);
			ASSERT_THAT(AreEqual(FName("Inherited"), GetBinding(*Subsystem, Collection, StopEventName, 0, ReleaseTimeName)));

			ExpectRemovedBindingWarnings(*TestRunner, 1);
			TArray<FSubsonicRemovedBinding> Removed;
			ASSERT_THAT(AreEqual(FName("Inherited"), Subsystem->RenameParameter(Collection, NAME_None, "Label", "Inherited", Removed)));
			ASSERT_THAT(AreEqual(1, Removed.Num()));
			ASSERT_THAT(IsTrue(Removed[0].Collection == Collection));
			ASSERT_THAT(AreEqual(StopEventName, Removed[0].EventName));
			ASSERT_THAT(AreEqual(ReleaseTimeName, Removed[0].PropertyPath));
			ASSERT_THAT(AreEqual(FName("Inherited"), Removed[0].ParameterName));
			const TOptional<FSubsonicParameterDescription> Renamed = DescribeParameter(*Subsystem, Collection, NAME_None, "Inherited");
			ASSERT_THAT(IsTrue(Renamed.IsSet()));
			ASSERT_THAT(IsTrue(Renamed->bIsPublic));
			ASSERT_THAT(IsFalse(Renamed->bIsInherited));
			ASSERT_THAT(AreEqual(FName(), GetBinding(*Subsystem, Collection, StopEventName, 0, ReleaseTimeName)));
			ASSERT_THAT(IsTrue(Core::BindingUtils::FindStaleBindings(Collection->GetDefinition(), Collection->GetHandle()).IsEmpty()));

			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			ASSERT_THAT(AreEqual(FName("Inherited"), GetBinding(*Subsystem, Collection, StopEventName, 0, ReleaseTimeName)));
			ASSERT_THAT(IsTrue(DescribeParameter(*Subsystem, Collection, NAME_None, "Label").IsSet()));
			ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
			ASSERT_THAT(AreEqual(FName(), GetBinding(*Subsystem, Collection, StopEventName, 0, ReleaseTimeName)));
		}

		TEST_METHOD(CollectionParameterNamesRefuseALoadedChildsEventsAndAudioObjects)
		{
			using namespace EventCollectionEditorSubsystemParametersTestPrivate;

			USubsonicEventCollection* Collection = MakeCollection();
			AddTestParameter(*Subsystem, Collection, NAME_None, GainName, EPropertyBagPropertyType::Float);
			USubsonicEventCollection* Child = MakeChild(*Collection);
			Subsystem->AddEvent(Child, "ChildPlay");
			Subsystem->AddAction(Child, "ChildPlay", FSubsonicEventAction_GeneratorSourceStop::StaticStruct());
			Subsystem->SetActionAudioHandle(Child, "ChildPlay", 0, SourceName.ToString());

			const int32 TransactionCount = TransactionBuffer->GetUndoableTransactionCount();
			FString Error = CaptureError(*TestRunner, TEXT("'ChildPlay' is already an event in this collection in '"), [this, Collection]()
			{
				AddTestParameter(*Subsystem, Collection, NAME_None, "ChildPlay", EPropertyBagPropertyType::Float);
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("'ChildPlay' is already an event in this collection in '"))));

			Error = CaptureError(*TestRunner, TEXT("'ChildPlay' is already an event in this collection in '"), [this, Collection]()
			{
				RenameTestParameter(*Subsystem, Collection, NAME_None, GainName, "ChildPlay");
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("which inherits from"))));

			Error = CaptureError(*TestRunner, TEXT("'Source_01' is already a"), [this, Collection]()
			{
				RenameTestParameter(*Subsystem, Collection, NAME_None, GainName, SourceName);
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("which inherits from"))));
			ASSERT_THAT(AreEqual(TransactionCount, TransactionBuffer->GetUndoableTransactionCount()));

			// An event's own parameter shares no names with the child.
			Subsystem->AddEvent(Collection, PlayEventName);
			ASSERT_THAT(AreEqual(FName("ChildPlay"), AddTestParameter(*Subsystem, Collection, PlayEventName, "ChildPlay", EPropertyBagPropertyType::Float)));
		}

		TEST_METHOD(OverrideInheritedEventDropsTheBindingsTheCollectionsParameterCantDrive)
		{
			using namespace EventCollectionEditorSubsystemParametersTestPrivate;

			// The parent's Play binds its Float Gain; the child has a public Bool Gain of its own, which comes first.
			USubsonicEventCollection* Parent = MakeCollection();
			AddTestParameter(*Subsystem, Parent, NAME_None, GainName, EPropertyBagPropertyType::Float, nullptr, true /* bIsPublic */);
			AddBoundStopEvent(*Subsystem, Parent, PlayEventName, GainName);
			USubsonicEventCollection* Child = MakeChild(*Parent);
			AddTestParameter(*Subsystem, Child, NAME_None, GainName, EPropertyBagPropertyType::Bool, nullptr, true /* bIsPublic */);

			ExpectRemovedBindingWarnings(*TestRunner, 1);
			Subsystem->OverrideInheritedEvent(Child, PlayEventName);
			ASSERT_THAT(IsTrue(GetBinding(*Subsystem, Child, PlayEventName, 0, ReleaseTimeName).IsNone()));
			ASSERT_THAT(AreEqual(GainName, GetBinding(*Subsystem, Parent, PlayEventName, 0, ReleaseTimeName)));
			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			const FSubsonicEventCollectionDescription Description = Subsystem->DescribeEventCollection(Child);
			const FSubsonicEventDescription* Event = FindEvent(Description, PlayEventName);
			ASSERT_THAT(IsNotNull(Event));
			ASSERT_THAT(IsTrue(Event->bIsInherited));

			// Redo copies the event again, without the binding.
			ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
			const FSubsonicEventCollectionDescription Redone = Subsystem->DescribeEventCollection(Child);
			const FSubsonicEventDescription* RedoneEvent = FindEvent(Redone, PlayEventName);
			ASSERT_THAT(IsNotNull(RedoneEvent));
			ASSERT_THAT(IsFalse(RedoneEvent->bIsInherited));
			ASSERT_THAT(IsTrue(GetBinding(*Subsystem, Child, PlayEventName, 0, ReleaseTimeName).IsNone()));
		}

		TEST_METHOD(RemoveReportsTheBindingsALoadedChildLoses)
		{
			using namespace EventCollectionEditorSubsystemParametersTestPrivate;

			USubsonicEventCollection* Collection = MakeCollection();
			AddTestParameter(*Subsystem, Collection, NAME_None, GainName, EPropertyBagPropertyType::Float, nullptr, true /* bIsPublic */);
			USubsonicEventCollection* Child = MakeChild(*Collection);
			AddBoundStopEvent(*Subsystem, Child, PlayEventName, GainName);

			ExpectRemovedBindingWarnings(*TestRunner, 1);
			const TArray<FSubsonicRemovedBinding> Removed = Subsystem->RemoveParameter(Collection, NAME_None, GainName);
			ASSERT_THAT(AreEqual(1, Removed.Num()));
			ASSERT_THAT(IsTrue(Removed[0].Collection == Child));
			ASSERT_THAT(IsTrue(GetBinding(*Subsystem, Child, PlayEventName, 0, ReleaseTimeName).IsNone()));
			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			ASSERT_THAT(AreEqual(GainName, GetBinding(*Subsystem, Child, PlayEventName, 0, ReleaseTimeName)));
			ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
			ASSERT_THAT(IsTrue(GetBinding(*Subsystem, Child, PlayEventName, 0, ReleaseTimeName).IsNone()));
		}

		TEST_METHOD(UndoRestoresAChildNoEditorMadeTransactional)
		{
			using namespace EventCollectionEditorSubsystemParametersTestPrivate;

			USubsonicEventCollection* Collection = MakeCollection();
			AddTestParameter(*Subsystem, Collection, NAME_None, GainName, EPropertyBagPropertyType::Float, nullptr, true /* bIsPublic */);

			// As a collection loaded but never opened, which has no RF_Transactional; scripted edits to it set the flag.
			USubsonicEventCollection* Child = NewObject<USubsonicEventCollection>(GetTransientPackage());
			Child->GetMutableDefinition().AddReferencedCollection(TScriptInterface<Core::ISubsonicEventCollectionCore>(Collection));
			const Core::FEventHandle EventHandle { .Collection = Child->GetHandle(), .EventName = PlayEventName };
			Core::FSubsonicEventCollectionDefinition& ChildDefinition = Child->GetMutableDefinition();
			ChildDefinition.AddEvent(PlayEventName);
			Core::FSubsonicEventActionDefinition* ActionDefinition = ChildDefinition.AddAction(EventHandle, INDEX_NONE);
			ASSERT_THAT(IsNotNull(ActionDefinition));
			ActionDefinition->SetAction(TInstancedStruct<Core::FSubsonicEventActionBase>::Make<FSubsonicEventAction_GeneratorSourceStop>());
			Core::FSubsonicEventActionBase* Action = ActionDefinition->GetMutableActionBase();
			ASSERT_THAT(IsNotNull(Action));
			Action->AddPropertyBinding(GainName, ReleaseTimeName);
			Child->ClearFlags(RF_Transactional);

			RenameTestParameter(*Subsystem, Collection, NAME_None, GainName, LevelName);
			ASSERT_THAT(AreEqual(LevelName, GetBinding(*Subsystem, Child, PlayEventName, 0, ReleaseTimeName)));
			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			ASSERT_THAT(AreEqual(GainName, GetBinding(*Subsystem, Child, PlayEventName, 0, ReleaseTimeName)));
			ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
			ASSERT_THAT(AreEqual(LevelName, GetBinding(*Subsystem, Child, PlayEventName, 0, ReleaseTimeName)));
		}

		TEST_METHOD(EditsRefuseReadOnlyCollectionsAndUnreadableAssets)
		{
			using namespace EventCollectionEditorSubsystemParametersTestPrivate;

			const FString AssetName = FString::Printf(TEXT("SSC_Test_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Short));
			USubsonicEventCollection* Collection = Subsystem->CreateEventCollection(TestFolder, AssetName);
			ASSERT_THAT(IsNotNull(Collection));
			AddBoundStopEvent(*Subsystem, Collection, PlayEventName, NAME_None);
			AddTestParameter(*Subsystem, Collection, NAME_None, GainName, EPropertyBagPropertyType::Float);
			AddTestParameter(*Subsystem, Collection, NAME_None, "Wave", EPropertyBagPropertyType::Object, USoundWave::StaticClass());

			// A wave in a folder the user can't see.
			const FString HiddenFolder = FString(TestFolder) + TEXT("_Hidden");
			UPackage* HiddenPackage = CreatePackage(*(HiddenFolder / AssetName));
			USoundWave* HiddenSound = NewObject<USoundWave>(HiddenPackage, *AssetName, RF_Public | RF_Standalone);

			IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
			AssetTools.GetFolderPermissionList()->AddDenyListItem(PermissionOwner, HiddenFolder);
			ON_SCOPE_EXIT
			{
				AssetTools.GetFolderPermissionList()->UnregisterOwner(PermissionOwner);
				AssetTools.GetWritableFolderPermissionList()->UnregisterOwner(PermissionOwner);
				ObjectTools::DeleteObjectsUnchecked({ Collection, HiddenSound });
			};

			FString Error = CaptureError(*TestRunner, TEXT("is not accessible"), [this, Collection, HiddenSound]()
			{
				Subsystem->SetParameterValue(Collection, NAME_None, "Wave", HiddenSound->GetPathName());
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("is not accessible"))));

			AssetTools.GetWritableFolderPermissionList()->AddDenyListItem(PermissionOwner, TestFolder);
			const TArray<TFunction<void()>> Calls = {
				[this, Collection]() { AddTestParameter(*Subsystem, Collection, NAME_None, LevelName, EPropertyBagPropertyType::Float); },
				[this, Collection]() { RenameTestParameter(*Subsystem, Collection, NAME_None, GainName, LevelName); },
				[this, Collection]() { Subsystem->SetParameterType(Collection, NAME_None, GainName, EPropertyBagPropertyType::Double); },
				[this, Collection]() { Subsystem->SetParameterValue(Collection, NAME_None, GainName, TEXT("1.0")); },
				[this, Collection]() { Subsystem->SetParameterPublic(Collection, NAME_None, GainName, true); },
				[this, Collection]() { Subsystem->RemoveParameter(Collection, NAME_None, GainName); },
				[this, Collection]() { Subsystem->OverrideInheritedParameter(Collection, GainName); },
				[this, Collection]() { Subsystem->BindActionProperty(Collection, PlayEventName, 0, ReleaseTimeName, GainName); },
				[this, Collection]() { Subsystem->UnbindActionProperty(Collection, PlayEventName, 0, ReleaseTimeName); }
			};

			// One pattern for every call, as one that matches several errors claims them all.
			TestRunner->AddExpectedMessagePlain(TEXT("is read-only"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, Calls.Num());
			for (const TFunction<void()>& Call : Calls)
			{
				Error = CaptureRaisedError([&Call]() { Call(); });
				ASSERT_THAT(IsTrue(Error.Contains(TEXT("is read-only"))));
			}
			const TOptional<FSubsonicParameterDescription> Unchanged = DescribeParameter(*Subsystem, Collection, NAME_None, GainName);
			ASSERT_THAT(IsTrue(Unchanged.IsSet()));
			ASSERT_THAT(IsTrue(Unchanged->Type == EPropertyBagPropertyType::Float));
		}
	};
} // namespace UE::Subsonic::Editor::Test
