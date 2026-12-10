// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Blueprint/ScriptExceptionCapture.h"
#include "CQTest.h"
#include "Editor.h"
#include "Engine/Texture2D.h"
#include "Sound/SoundWave.h"
#include "ScopedTransaction.h"
#include "StandardActions/SubsonicAction_GeneratorSource.h"
#include "StructUtils/PropertyBag.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionEditorSubsystem.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicGeneratorSourceParameterStore.h"
#include "SubsonicSourceParameterEdits.h"
#include "Tests/SubsonicEditorTestTransactions.h"
#include "UObject/Package.h"


namespace UE::Subsonic::Editor::Test
{
	namespace EventCollectionEditorSubsystemSourceParametersTestPrivate
	{
		const FName PlayEventName = "Play";
		const FName PlayStorePath = "Context.SourceParameters";
		const FName SetStorePath = "SourceParameters";

		// Transactional; Modify records nothing without it.
		USubsonicEventCollection* MakeCollection(USubsonicEventCollectionEditorSubsystem& Subsystem)
		{
			USubsonicEventCollection* Collection = NewObject<USubsonicEventCollection>(GetTransientPackage(), NAME_None, RF_Transactional);
			Subsystem.AddEvent(Collection, PlayEventName);
			Subsystem.AddAction(Collection, PlayEventName, FSubsonicEventAction_GeneratorSourcePlay::StaticStruct());
			Subsystem.AddAction(Collection, PlayEventName, FSubsonicEventAction_GeneratorSourceSetParameters::StaticStruct());
			return Collection;
		}

		// The store of the action at ActionIndex of Play: Play Source's context store at 0, Set Parameters' own at 1.
		FGeneratorSourceParameterStore* FindMutableStore(USubsonicEventCollection& Collection, int32 ActionIndex)
		{
			const Core::FActionHandle Handle { .Event = { .Collection = Collection.GetHandle(), .EventName = PlayEventName }, .Index = ActionIndex };
			Core::FSubsonicEventActionDefinition* Definition = Collection.GetMutableDefinition().FindMutableAction(Handle);
			if (!Definition)
			{
				return nullptr;
			}

			Core::FSubsonicEventActionBase* Action = Definition->GetMutableActionBase();
			const UScriptStruct* ActionStruct = Definition->GetAction().GetScriptStruct();
			if (Action && ActionStruct == FSubsonicEventAction_GeneratorSourcePlay::StaticStruct())
			{
				return &static_cast<FSubsonicEventAction_GeneratorSourcePlay*>(Action)->Context.SourceParameters;
			}
			const bool bIsSetParameters = Action && ActionStruct == FSubsonicEventAction_GeneratorSourceSetParameters::StaticStruct();
			FSubsonicEventAction_GeneratorSourceSetParameters* SetParameters = bIsSetParameters ? static_cast<FSubsonicEventAction_GeneratorSourceSetParameters*>(Action) : nullptr;
			return SetParameters ? &SetParameters->SourceParameters : nullptr;
		}

		TArray<FName> GetCandidateNames(const TArray<FSubsonicSourceParameterCandidate>& Candidates)
		{
			TArray<FName> Names;
			for (const FSubsonicSourceParameterCandidate& Candidate : Candidates)
			{
				Names.Add(Candidate.Name);
			}
			Names.Sort(FNameLexicalLess());
			return Names;
		}

		TArray<FName> GetCandidateNames(const TMap<FName, TArray<FAvailableSourceParameter>>& Candidates)
		{
			TArray<FName> Names;
			for (const TPair<FName, TArray<FAvailableSourceParameter>>& Group : Candidates)
			{
				for (const FAvailableSourceParameter& Candidate : Group.Value)
				{
					Names.Add(Candidate.Info.ParameterName);
				}
			}
			Names.Sort(FNameLexicalLess());
			return Names;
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
	} // namespace EventCollectionEditorSubsystemSourceParametersTestPrivate

	TEST_CLASS_WITH_FLAGS(EventCollectionEditorSubsystemSourceParametersTest, "Audio.Subsonic.Editor",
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

		TEST_METHOD(CandidatesAreWhatEachStoresSetParameterMenuLists)
		{
			using namespace EventCollectionEditorSubsystemSourceParametersTestPrivate;

			USubsonicEventCollection* Collection = MakeCollection(*Subsystem);
			FGeneratorSourceParameterStore* PlayStore = FindMutableStore(*Collection, 0);
			FGeneratorSourceParameterStore* SetStore = FindMutableStore(*Collection, 1);
			ASSERT_THAT(IsNotNull(PlayStore));
			ASSERT_THAT(IsNotNull(SetStore));

			// Play Source's store is its context's, whose candidates resolve against the context's sound.
			const TArray<FSubsonicSourceParameterCandidate> PlayCandidates = Subsystem->GetSourceParameterCandidates(Collection, PlayEventName, 0, PlayStorePath);
			ASSERT_THAT(IsFalse(PlayCandidates.IsEmpty()));
			const TMap<FName, TArray<FAvailableSourceParameter>> PlayMenu = SourceParameterEdits::GetCandidates(*PlayStore, { .bIsContextStore = true, .Sound = nullptr }, TSet<FName>());
			ASSERT_THAT(IsTrue(GetCandidateNames(PlayCandidates) == GetCandidateNames(PlayMenu)));

			// Set Parameters' store is a bare store, which offers the built-ins alone.
			const TArray<FSubsonicSourceParameterCandidate> SetCandidates = Subsystem->GetSourceParameterCandidates(Collection, PlayEventName, 1, SetStorePath);
			const TMap<FName, TArray<FAvailableSourceParameter>> SetMenu = SourceParameterEdits::GetCandidates(*SetStore, SourceParameterEdits::FStoreSound(), TSet<FName>());
			ASSERT_THAT(IsTrue(GetCandidateNames(SetCandidates) == GetCandidateNames(SetMenu)));
			ASSERT_THAT(IsFalse(SetCandidates.IsEmpty()));
			ASSERT_THAT(IsFalse(SetCandidates[0].Group.IsNone()));
		}

		TEST_METHOD(SetSourceParameterMatchesTheMenuPickAndUndoes)
		{
			using namespace EventCollectionEditorSubsystemSourceParametersTestPrivate;

			USubsonicEventCollection* Scripted = MakeCollection(*Subsystem);
			USubsonicEventCollection* Picked = MakeCollection(*Subsystem);
			const TArray<FSubsonicSourceParameterCandidate> Candidates = Subsystem->GetSourceParameterCandidates(Scripted, PlayEventName, 1, SetStorePath);
			ASSERT_THAT(IsFalse(Candidates.IsEmpty()));
			const FName ParameterName = Candidates[0].Name;
			const int32 TransactionCount = TransactionBuffer->GetUndoableTransactionCount();

			Subsystem->SetSourceParameter(Scripted, PlayEventName, 1, SetStorePath, ParameterName);
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer->GetUndoableTransactionCount()));
			ASSERT_THAT(IsTrue(Subsystem->GetSourceParameterNames(Scripted, PlayEventName, 1, SetStorePath).Contains(ParameterName)));

			// The menu pick the parameter store customization makes (see OnSetParameter).
			{
				FScopedTransaction Transaction(INVTEXT("Set Parameter"));
				Picked->Modify();
				FGeneratorSourceParameterStore* PickedStore = FindMutableStore(*Picked, 1);
				ASSERT_THAT(IsNotNull(PickedStore));
				ASSERT_THAT(IsTrue(SourceParameterEdits::SetParameter(*PickedStore, SourceParameterEdits::FStoreSound(), ParameterName)));
			}
			ASSERT_THAT(IsTrue(Subsystem->GetSourceParameterNames(Scripted, PlayEventName, 1, SetStorePath) == Subsystem->GetSourceParameterNames(Picked, PlayEventName, 1, SetStorePath)));

			// A set parameter is no candidate any longer, and setting it again is refused.
			const TArray<FSubsonicSourceParameterCandidate> After = Subsystem->GetSourceParameterCandidates(Scripted, PlayEventName, 1, SetStorePath);
			ASSERT_THAT(IsFalse(GetCandidateNames(After).Contains(ParameterName)));
			const FString Error = CaptureError(*TestRunner, TEXT("SetSourceParameter: can't set"), [this, Scripted, ParameterName]()
			{
				Subsystem->SetSourceParameter(Scripted, PlayEventName, 1, SetStorePath, ParameterName);
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("the store sets it already"))));

			// The pick is on the buffer after the script's edit.
			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			ASSERT_THAT(IsFalse(Subsystem->GetSourceParameterNames(Scripted, PlayEventName, 1, SetStorePath).Contains(ParameterName)));
			ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
			ASSERT_THAT(IsTrue(Subsystem->GetSourceParameterNames(Scripted, PlayEventName, 1, SetStorePath).Contains(ParameterName)));

			// A context store takes a candidate the same way.
			const TArray<FSubsonicSourceParameterCandidate> PlayCandidates = Subsystem->GetSourceParameterCandidates(Scripted, PlayEventName, 0, PlayStorePath);
			ASSERT_THAT(IsFalse(PlayCandidates.IsEmpty()));
			Subsystem->SetSourceParameter(Scripted, PlayEventName, 0, PlayStorePath, PlayCandidates[0].Name);
			ASSERT_THAT(IsTrue(Subsystem->GetSourceParameterNames(Scripted, PlayEventName, 0, PlayStorePath).Contains(PlayCandidates[0].Name)));
		}

		TEST_METHOD(SetActionPropertySetsASourceParameterValueAsItsRowDoes)
		{
			using namespace EventCollectionEditorSubsystemSourceParametersTestPrivate;

			USubsonicEventCollection* Collection = MakeCollection(*Subsystem);
			const FName VolumeName = "Volume";
			const int32 ActionIndices[] = { 0, 1 };
			const FName StorePaths[] = { PlayStorePath, SetStorePath };
			for (int32 Index = 0; Index < UE_ARRAY_COUNT(ActionIndices); ++Index)
			{
				const int32 ActionIndex = ActionIndices[Index];
				const FName StorePath = StorePaths[Index];
				Subsystem->SetSourceParameter(Collection, PlayEventName, ActionIndex, StorePath, VolumeName);

				// The row edits the bag entry, the path a binding to it uses.
				const FString ValuePath = StorePath.ToString() + TEXT(".Parameters.Volume");
				Subsystem->SetActionProperty(Collection, PlayEventName, ActionIndex, FName(*ValuePath), TEXT("0.25"));

				const FGeneratorSourceParameterStore* Store = FindMutableStore(*Collection, ActionIndex);
				ASSERT_THAT(IsNotNull(Store));
				const TValueOrError<float, EPropertyBagResult> Value = Store->GetConstParameters().GetValueFloat(VolumeName);
				ASSERT_THAT(IsTrue(Value.HasValue()));
				ASSERT_THAT(IsNear(0.25f, Value.GetValue(), UE_KINDA_SMALL_NUMBER));
			}
		}

		TEST_METHOD(CustomParametersAreAddedAndRemovedAsTheMenuAndRowDo)
		{
			using namespace EventCollectionEditorSubsystemSourceParametersTestPrivate;

			USubsonicEventCollection* Collection = MakeCollection(*Subsystem);
			const int32 TransactionCount = TransactionBuffer->GetUndoableTransactionCount();
			Subsystem->AddCustomSourceParameter(Collection, PlayEventName, 1, SetStorePath, "Brightness", EPropertyBagPropertyType::Float);
			Subsystem->AddCustomSourceParameter(Collection, PlayEventName, 1, SetStorePath, "Steps", EPropertyBagPropertyType::Int32, nullptr, EPropertyBagContainerType::Array);
			ASSERT_THAT(AreEqual(TransactionCount + 2, TransactionBuffer->GetUndoableTransactionCount()));
			TArray<FName> Names = Subsystem->GetSourceParameterNames(Collection, PlayEventName, 1, SetStorePath);
			ASSERT_THAT(IsTrue(Names.Contains("Brightness")));
			ASSERT_THAT(IsTrue(Names.Contains("Steps")));
			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			ASSERT_THAT(IsFalse(Subsystem->GetSourceParameterNames(Collection, PlayEventName, 1, SetStorePath).Contains("Steps")));
			ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
			ASSERT_THAT(IsTrue(Subsystem->GetSourceParameterNames(Collection, PlayEventName, 1, SetStorePath).Contains("Steps")));

			// A typed name is trimmed, and an object type takes a class the store supports.
			Subsystem->AddCustomSourceParameter(Collection, PlayEventName, 1, SetStorePath, FName(TEXT(" Glow ")), EPropertyBagPropertyType::Bool);
			Subsystem->AddCustomSourceParameter(Collection, PlayEventName, 1, SetStorePath, "Layer", EPropertyBagPropertyType::Object, USoundWave::StaticClass());
			Names = Subsystem->GetSourceParameterNames(Collection, PlayEventName, 1, SetStorePath);
			ASSERT_THAT(IsTrue(Names.Contains("Glow")));
			ASSERT_THAT(IsTrue(Names.Contains("Layer")));

			const TArray<FSubsonicSourceParameterCandidate> BuiltIns = Subsystem->GetSourceParameterCandidates(Collection, PlayEventName, 1, SetStorePath);
			ASSERT_THAT(IsFalse(BuiltIns.IsEmpty()));
			struct FRefusedCase
			{
				FName Name;
				EPropertyBagPropertyType Type;
				EPropertyBagContainerType ContainerType;
				const TCHAR* Expected;
				UObject* TypeObject = nullptr;
			};
			const TArray<FRefusedCase> Cases = {
				{ "Brightness", EPropertyBagPropertyType::Float, EPropertyBagContainerType::None, TEXT("can't add 'Brightness' to 'SourceParameters': 'Brightness' is already set") },
				{ FName(TEXT(" Brightness ")), EPropertyBagPropertyType::Float, EPropertyBagContainerType::None, TEXT("can't add ' Brightness ' to 'SourceParameters': 'Brightness' is already set") },
				{ BuiltIns[0].Name, EPropertyBagPropertyType::Float, EPropertyBagContainerType::None, TEXT("is a built-in parameter") },
				{ NAME_None, EPropertyBagPropertyType::Float, EPropertyBagContainerType::None, TEXT("can't add '' to 'SourceParameters': ParameterName must not be None or blank") },
				{ FName(TEXT(" ")), EPropertyBagPropertyType::Float, EPropertyBagContainerType::None, TEXT("can't add ' ' to 'SourceParameters': ParameterName must not be None or blank") }
			};
			for (const FRefusedCase& Case : Cases)
			{
				const FString Error = CaptureError(*TestRunner, Case.Expected, [this, Collection, &Case]()
				{
					Subsystem->AddCustomSourceParameter(Collection, PlayEventName, 1, SetStorePath, Case.Name, Case.Type, nullptr, Case.ContainerType);
				});
				ASSERT_THAT(IsTrue(Error.Contains(TEXT("AddCustomSourceParameter"))));
			}

			// A context store takes no custom parameter.
			const FString ContextError = CaptureError(*TestRunner, TEXT("AddCustomSourceParameter: can't add 'Brightness' to 'Context.SourceParameters'"), [this, Collection]()
			{
				Subsystem->AddCustomSourceParameter(Collection, PlayEventName, 0, PlayStorePath, "Brightness", EPropertyBagPropertyType::Float);
			});
			ASSERT_THAT(IsTrue(ContextError.Contains(TEXT("only on a store outside a sound context"))));

			// A type a custom parameter can't take: a Double, a Set, and an unsupported object class. One pattern claims all three.
			TestRunner->AddExpectedMessagePlain(TEXT("AddCustomSourceParameter: the Add Custom Parameter menu doesn't offer that type"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 3);
			const TArray<TFunction<void()>> TypeCalls = {
				[this, Collection]() { Subsystem->AddCustomSourceParameter(Collection, PlayEventName, 1, SetStorePath, "Ratio", EPropertyBagPropertyType::Double); },
				[this, Collection]() { Subsystem->AddCustomSourceParameter(Collection, PlayEventName, 1, SetStorePath, "Ratio", EPropertyBagPropertyType::Float, nullptr, EPropertyBagContainerType::Set); },
				[this, Collection]() { Subsystem->AddCustomSourceParameter(Collection, PlayEventName, 1, SetStorePath, "Picture", EPropertyBagPropertyType::Object, UTexture2D::StaticClass()); }
			};
			for (const TFunction<void()>& Call : TypeCalls)
			{
				const FString TypeError = CaptureRaisedError([&Call]() { Call(); });
				ASSERT_THAT(IsTrue(TypeError.Contains(TEXT("Object with TypeObject a class it lists"))));
			}

			const FString MenuError = CaptureError(*TestRunner, TEXT("SetSourceParameter: can't set 'NotOffered'"), [this, Collection]()
			{
				Subsystem->SetSourceParameter(Collection, PlayEventName, 1, SetStorePath, "NotOffered");
			});
			ASSERT_THAT(IsTrue(MenuError.Contains(TEXT("add a sound input it doesn't list with AddCustomSourceParameter"))));

			Subsystem->RemoveSourceParameter(Collection, PlayEventName, 1, SetStorePath, "Brightness");
			Names = Subsystem->GetSourceParameterNames(Collection, PlayEventName, 1, SetStorePath);
			ASSERT_THAT(IsFalse(Names.Contains("Brightness")));
			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			ASSERT_THAT(IsTrue(Subsystem->GetSourceParameterNames(Collection, PlayEventName, 1, SetStorePath).Contains("Brightness")));
			ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));

			const FString Error = CaptureError(*TestRunner, TEXT("RemoveSourceParameter: 'SourceParameters' sets no parameter 'Brightness'"), [this, Collection]()
			{
				Subsystem->RemoveSourceParameter(Collection, PlayEventName, 1, SetStorePath, "Brightness");
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("see GetSourceParameterNames"))));
		}

		TEST_METHOD(SourceParameterFunctionsRefuseAPathThatIsNoStoreAndInheritedEvents)
		{
			using namespace EventCollectionEditorSubsystemSourceParametersTestPrivate;

			USubsonicEventCollection* Parent = MakeCollection(*Subsystem);
			USubsonicEventCollection* Child = NewObject<USubsonicEventCollection>(GetTransientPackage(), NAME_None, RF_Transactional);
			Subsystem->AddParent(Child, Parent);

			FString Error = CaptureError(*TestRunner, TEXT("GetSourceParameterCandidates: 'Context' on action 0 of event 'Play' is not a source parameter store"), [this, Parent]()
			{
				Subsystem->GetSourceParameterCandidates(Parent, PlayEventName, 0, "Context");
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("such as 'Context.SourceParameters'"))));

			Error = CaptureError(*TestRunner, TEXT("SetSourceParameter: 'Missing' on action 1"), [this, Parent]()
			{
				Subsystem->SetSourceParameter(Parent, PlayEventName, 1, "Missing", "Volume");
			});
			ASSERT_THAT(IsFalse(Error.IsEmpty()));

			// An inherited event's stores read, and edits ask for an override.
			ASSERT_THAT(IsFalse(Subsystem->GetSourceParameterCandidates(Child, PlayEventName, 0, PlayStorePath).IsEmpty()));
			Error = CaptureError(*TestRunner, TEXT("AddCustomSourceParameter: event 'Play' is inherited from"), [this, Child]()
			{
				Subsystem->AddCustomSourceParameter(Child, PlayEventName, 0, PlayStorePath, "Brightness", EPropertyBagPropertyType::Float);
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("call OverrideInheritedEvent"))));
			Error = CaptureError(*TestRunner, TEXT("RemoveSourceParameter: event 'Play' is inherited from"), [this, Child]()
			{
				Subsystem->RemoveSourceParameter(Child, PlayEventName, 0, PlayStorePath, "Brightness");
			});
			ASSERT_THAT(IsFalse(Error.IsEmpty()));

			Error = CaptureError(*TestRunner, TEXT("GetSourceParameterNames: '"), [this, Parent]()
			{
				Subsystem->GetSourceParameterNames(Parent, "Missing", 0, PlayStorePath);
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("has no event 'Missing'"))));

			Error = CaptureError(*TestRunner, TEXT("GetSourceParameterNames: ActionIndex 5 is out of range"), [this, Parent]()
			{
				Subsystem->GetSourceParameterNames(Parent, PlayEventName, 5, PlayStorePath);
			});
			ASSERT_THAT(IsFalse(Error.IsEmpty()));

			Error = CaptureError(*TestRunner, TEXT("SetSourceParameter: Collection must not be null"), [this]()
			{
				Subsystem->SetSourceParameter(nullptr, PlayEventName, 0, PlayStorePath, "Volume");
			});
			ASSERT_THAT(IsFalse(Error.IsEmpty()));
		}
	};
} // namespace UE::Subsonic::Editor::Test
