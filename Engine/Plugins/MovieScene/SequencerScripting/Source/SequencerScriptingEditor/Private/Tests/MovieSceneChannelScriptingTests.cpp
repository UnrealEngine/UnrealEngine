// Copyright Epic Games, Inc. All Rights Reserved.

#include "ExtensionLibraries/MovieSceneSectionExtensions.h"
#include "ExtensionLibraries/SequencerScriptingRangeExtensions.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Camera/CameraShakeBase.h"
#include "Channels/MovieSceneCameraShakeSourceTriggerChannel.h"
#include "Channels/MovieSceneChannelProxy.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Editor/AssetReferenceFilter.h"
#include "Editor/EditorEngine.h"
#include "Editor/TransBuffer.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "IAssetTools.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "LevelSequence.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/NamePermissionList.h"
#include "Misc/ScopeExit.h"
#include "MovieScene.h"
#include "MovieSceneScriptingChannel.h"
#include "ScopedTransaction.h"
#include "Sections/MovieSceneCameraShakeSourceTriggerSection.h"
#include "Sections/MovieSceneFloatSection.h"
#include "Sections/MovieSceneParameterSection.h"
#include "SequencerScriptingAccess.h"
#include "SequencerScriptingRange.h"
#include "SequencerScriptingTestErrorCapture.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Tracks/MovieSceneCameraShakeSourceTriggerTrack.h"
#include "Tracks/MovieSceneFloatTrack.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

namespace UE::SequencerScripting::Tests
{
	TArray<TSharedPtr<FJsonValue>> ParseChannelKeys(const FString& Json)
	{
		TArray<TSharedPtr<FJsonValue>> Keys;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
		FJsonSerializer::Deserialize(Reader, Keys);
		return Keys;
	}

	using FFloatChannelImpl = TMovieSceneScriptingChannel<FMovieSceneFloatChannel, UMovieSceneScriptingKey, float>;

	class FRejectAllReferenceFilter final : public IAssetReferenceFilter
	{
	public:
		virtual bool PassesFilter(const FAssetData& AssetData, FText* OutOptionalFailureReason = nullptr) const override
		{
			if (OutOptionalFailureReason)
			{
				*OutOptionalFailureReason = FText::FromString(TEXT("Rejected for channel test"));
			}
			return false;
		}
	};

	/** A Blueprint camera shake in a folder of its own, so a test can hide the folder or refuse references to it. */
	struct FBlueprintShakeFixture
	{
		FBlueprintShakeFixture()
			: Owner(*FGuid::NewGuid().ToString())
			, FolderPath(FString::Printf(TEXT("/Game/Automation/CameraShakePermissions/%s"), *Owner.ToString()))
		{
			Package.Reset(CreatePackage(*(FolderPath + TEXT("/Shake"))));
			Blueprint.Reset(FKismetEditorUtilities::CreateBlueprint(UCameraShakeBase::StaticClass(), Package.Get(), TEXT("Shake"),
				BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass()));
		}

		~FBlueprintShakeFixture()
		{
			IAssetTools::Get().GetFolderPermissionList()->UnregisterOwner(Owner);
			Blueprint->ClearFlags(RF_Public | RF_Standalone);
			Package->SetDirtyFlag(false);
		}

		FName Owner;
		FString FolderPath;
		TStrongObjectPtr<UPackage> Package;
		TStrongObjectPtr<UBlueprint> Blueprint;
	};
}

BEGIN_DEFINE_SPEC(FMovieSceneChannelScriptingSpec, "AI.Sequencer.MovieSceneChannelScripting",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	TStrongObjectPtr<ULevelSequence> Sequence;
	UMovieScene::FIsTrackClassAllowedEvent PreviousClassFilter;
END_DEFINE_SPEC(FMovieSceneChannelScriptingSpec)

void FMovieSceneChannelScriptingSpec::Define()
{
	BeforeEach([this]()
	{
		// A project's track class filter must not make track creation fail underneath the specs.
		PreviousClassFilter = UMovieScene::IsTrackClassAllowedEvent;
		UMovieScene::IsTrackClassAllowedEvent.BindLambda([](UClass*)
		{
			return true;
		});
		Sequence.Reset(NewObject<ULevelSequence>(GetTransientPackage(), NAME_None, RF_Transactional));
		Sequence->Initialize();
		Sequence->GetMovieScene()->SetDisplayRate(FFrameRate(24, 1));
		Sequence->GetMovieScene()->SetTickResolutionDirectly(FFrameRate(24000, 1));
	});

	AfterEach([this]()
	{
		Sequence.Reset();
		UMovieScene::IsTrackClassAllowedEvent = PreviousClassFilter;
	});

	Describe("Camera shake source trigger channel", [this]()
	{
		It("is listed, snapshots its keys and removes them", [this]()
		{
			UMovieSceneCameraShakeSourceTriggerTrack* Track = Sequence->GetMovieScene()->AddTrack<UMovieSceneCameraShakeSourceTriggerTrack>();
			UMovieSceneSection* Section = Track->CreateNewSection();
			Track->AddSection(*Section);
			FMovieSceneCameraShakeSourceTrigger Trigger(UCameraShakeBase::StaticClass());
			Trigger.PlayScale = 2.f;
			Section->GetChannelProxy().GetChannel<FMovieSceneCameraShakeSourceTriggerChannel>(0)->GetData().AddKey(FFrameNumber(10000), Trigger);

			const TArray<UMovieSceneScriptingChannel*> Channels = UMovieSceneSectionExtensions::GetAllChannels(Section);
			if (!TestEqual(TEXT("One scripting channel"), Channels.Num(), 1))
			{
				return;
			}
			TestEqual(TEXT("Trigger wrapper"), Channels[0]->GetClass()->GetName(), FString(TEXT("MovieSceneScriptingCameraShakeSourceTriggerChannel")));
			TestEqual(TEXT("One key"), Channels[0]->GetKeys().Num(), 1);

			const TArray<TSharedPtr<FJsonValue>> Keys = UE::SequencerScripting::Tests::ParseChannelKeys(UMovieSceneSectionExtensions::GetChannelKeys(Section, NAME_None));
			if (TestEqual(TEXT("One key snapshot"), Keys.Num(), 1))
			{
				const TSharedPtr<FJsonObject> Value = Keys[0]->AsObject()->GetObjectField(TEXT("value"));
				TestEqual(TEXT("Display frame"), Keys[0]->AsObject()->GetIntegerField(TEXT("frame")), 10);
				TestEqual(TEXT("Shake class"), Value->GetStringField(TEXT("shakeClass")), UCameraShakeBase::StaticClass()->GetPathName());
				TestEqual(TEXT("Play scale"), Value->GetNumberField(TEXT("playScale")), 2.0);
				TestEqual(TEXT("Play space"), Value->GetStringField(TEXT("playSpace")), FString(TEXT("CameraLocal")));
			}

			TestTrue(TEXT("Key removed"), UMovieSceneSectionExtensions::RemoveChannelKeyAtFrame(Section, NAME_None, 10));
			TestEqual(TEXT("No keys left"), Channels[0]->GetKeys().Num(), 0);
		});

		It("lists a native shake class while the asset folder permissions hide native types", [this]()
		{
			UMovieSceneCameraShakeSourceTriggerTrack* Track = Sequence->GetMovieScene()->AddTrack<UMovieSceneCameraShakeSourceTriggerTrack>();
			UMovieSceneSection* Section = Track->CreateNewSection();
			Track->AddSection(*Section);
			Section->GetChannelProxy().GetChannel<FMovieSceneCameraShakeSourceTriggerChannel>(0)->GetData().AddKey(FFrameNumber(0),
				FMovieSceneCameraShakeSourceTrigger(UCameraShakeBase::StaticClass()));

			const FName Owner(*FGuid::NewGuid().ToString());
			IAssetTools::Get().GetFolderPermissionList()->AddDenyListItem(Owner, TEXT("/Script"));
			ON_SCOPE_EXIT
			{
				IAssetTools::Get().GetFolderPermissionList()->UnregisterOwner(Owner);
			};
			FString Snapshot;
			const TArray<FString> Errors = UE::SequencerScripting::Tests::CaptureScriptErrors([Section, &Snapshot]()
			{
				Snapshot = UMovieSceneSectionExtensions::GetChannelKeys(Section, NAME_None);
			});
			TestTrue(TEXT("Listing a native shake class raises nothing"), Errors.IsEmpty());
			const TArray<TSharedPtr<FJsonValue>> Keys = UE::SequencerScripting::Tests::ParseChannelKeys(Snapshot);
			if (TestEqual(TEXT("One key snapshot"), Keys.Num(), 1))
			{
				const TSharedPtr<FJsonObject> Key = Keys[0].IsValid() ? Keys[0]->AsObject() : nullptr;
				const TSharedPtr<FJsonObject>* Value = nullptr;
				const bool bHasValue = Key.IsValid() && Key->TryGetObjectField(TEXT("value"), Value) && Value && Value->IsValid();
				TestTrue(TEXT("The key snapshot has a value object"), bHasValue);
				if (bHasValue && Value)
				{
					TestEqual(TEXT("Native shake class"), (*Value)->GetStringField(TEXT("shakeClass")), UCameraShakeBase::StaticClass()->GetPathName());
				}
			}
		});

		It("only lets a script reference a shake class the editor's pickers would offer", [this]()
		{
			using namespace UE::SequencerScripting::Tests;
			UMovieSceneCameraShakeSourceTriggerTrack* Track = Sequence->GetMovieScene()->AddTrack<UMovieSceneCameraShakeSourceTriggerTrack>();
			UMovieSceneSection* Section = Track->CreateNewSection();
			Track->AddSection(*Section);
			FBlueprintShakeFixture Shake;
			UClass* ShakeClass = Shake.Blueprint->GeneratedClass;
			if (!TestNotNull(TEXT("Blueprint shake class"), ShakeClass))
			{
				return;
			}

			TArray<FString> Errors = CaptureScriptErrors([Section, ShakeClass]()
			{
				UE::SequencerScripting::CheckAssetReferenceForScripting(Section, nullptr);
				UE::SequencerScripting::CheckAssetReferenceForScripting(Section, UCameraShakeBase::StaticClass());
				UE::SequencerScripting::CheckAssetReferenceForScripting(Section, ShakeClass);
			});
			TestTrue(TEXT("Null, native and visible classes pass"), Errors.IsEmpty());

			IAssetTools::Get().GetFolderPermissionList()->AddDenyListItem(Shake.Owner, Shake.FolderPath);
			Errors = CaptureScriptErrors([Section, ShakeClass]()
			{
				UE::SequencerScripting::CheckAssetReferenceForScripting(Section, ShakeClass);
			});
			TestTrue(TEXT("Hidden class rejected"), IsSingleError(Errors, TEXT("is not visible in this editor")));

			// A key that already triggers a hidden shake does not reveal the class through its value or the key snapshot.
			Section->GetChannelProxy().GetChannel<FMovieSceneCameraShakeSourceTriggerChannel>(0)->GetData().AddKey(FFrameNumber(0), FMovieSceneCameraShakeSourceTrigger(ShakeClass));
			const TArray<UMovieSceneScriptingChannel*> Channels = UMovieSceneSectionExtensions::GetAllChannels(Section);
			const TArray<UMovieSceneScriptingKey*> Keys = Channels.Num() == 1 ? Channels[0]->GetKeys() : TArray<UMovieSceneScriptingKey*>();
			if (TestEqual(TEXT("One key"), Keys.Num(), 1))
			{
				UFunction* GetValueFunction = Keys[0]->FindFunction(TEXT("GetValue"));
				if (TestNotNull(TEXT("GetValue"), GetValueFunction))
				{
					TArray<uint8> Params;
					Params.SetNumZeroed(GetValueFunction->ParmsSize);
					GetValueFunction->InitializeStruct(Params.GetData());
					Errors = CaptureScriptErrors([&Keys, GetValueFunction, &Params]()
					{
						Keys[0]->ProcessEvent(GetValueFunction, Params.GetData());
					});
					const FMovieSceneCameraShakeSourceTrigger* Value = GetValueFunction->GetReturnProperty()->ContainerPtrToValuePtr<FMovieSceneCameraShakeSourceTrigger>(Params.GetData());
					TestTrue(TEXT("Hidden class value rejected"), IsSingleError(Errors, TEXT("shake class of this key is not visible")));
					TestNull(TEXT("Hidden class not returned"), Value->ShakeClass.Get());
					GetValueFunction->DestroyStruct(Params.GetData());
				}
				const TArray<TSharedPtr<FJsonValue>> Snapshot = ParseChannelKeys(UMovieSceneSectionExtensions::GetChannelKeys(Section, NAME_None));
				if (TestEqual(TEXT("One key snapshot"), Snapshot.Num(), 1))
				{
					TestEqual(TEXT("Hidden class masked in snapshot"), Snapshot[0]->AsObject()->GetObjectField(TEXT("value"))->GetStringField(TEXT("shakeClass")), FString(TEXT("<inaccessible asset>")));
				}
			}
			IAssetTools::Get().GetFolderPermissionList()->UnregisterOwner(Shake.Owner);

			const UEditorEngine::FOnMakeAssetReferenceFilter OriginalFilter = GEditor->OnMakeAssetReferenceFilter();
			GEditor->OnMakeAssetReferenceFilter().BindLambda([](const FAssetReferenceFilterContext&) -> TSharedPtr<IAssetReferenceFilter>
			{
				return MakeShared<FRejectAllReferenceFilter>();
			});
			Errors = CaptureScriptErrors([Section, ShakeClass]()
			{
				UE::SequencerScripting::CheckAssetReferenceForScripting(Section, ShakeClass);
				UE::SequencerScripting::CheckAssetReferenceForScripting(Section, UCameraShakeBase::StaticClass());
			});
			GEditor->OnMakeAssetReferenceFilter() = OriginalFilter;
			TestTrue(TEXT("Refused reference rejected, native class still passes"), IsSingleError(Errors, TEXT("Rejected for channel test")));
		});
	});

	Describe("Scripting ranges", [this]()
	{
		It("reads a range built in script as display rate frames when evaluating keys", [this]()
		{
			UMovieSceneFloatTrack* Track = Sequence->GetMovieScene()->AddTrack<UMovieSceneFloatTrack>();
			UMovieSceneFloatSection* Section = CastChecked<UMovieSceneFloatSection>(Track->CreateNewSection());
			Track->AddSection(*Section);
			UMovieSceneSectionExtensions::SetRange(Section, 0, 100);
			FMovieSceneFloatChannel& Channel = Section->GetChannel();
			Channel.AddLinearKey(FFrameNumber(0), 0.f);
			Channel.AddLinearKey(FFrameNumber(100000), 100.f);

			FSequencerScriptingRange ScriptRange;
			TestFalse(TEXT("A range built in script has no frame rate"), ScriptRange.HasFrameRate());
			USequencerScriptingRangeExtensions::SetStartFrame(ScriptRange, 45);
			USequencerScriptingRangeExtensions::SetEndFrame(ScriptRange, 46);

			const TMovieSceneChannelHandle<FMovieSceneFloatChannel> Handle = Section->GetChannelProxy().MakeHandle<FMovieSceneFloatChannel>(0);
			const TArray<float> Values = UE::SequencerScripting::Tests::FFloatChannelImpl::EvaluateKeysInChannel(Handle, Sequence.Get(), ScriptRange, FFrameRate(24, 1));
			if (TestEqual(TEXT("One sample per display frame"), Values.Num(), 1))
			{
				// Display frame 45 is tick 45000, so the linear 0-100 ramp over 100000 ticks reads 45.
				TestEqual(TEXT("Sampled at display frame 45"), Values[0], 45.f, 0.01f);
			}
		});

		It("keeps the frame rate of a computed range when transforming keys in display rate", [this]()
		{
			UMovieSceneFloatTrack* Track = Sequence->GetMovieScene()->AddTrack<UMovieSceneFloatTrack>();
			UMovieSceneFloatSection* Section = CastChecked<UMovieSceneFloatSection>(Track->CreateNewSection());
			Track->AddSection(*Section);
			UMovieSceneSectionExtensions::SetRange(Section, 0, 100);
			FMovieSceneFloatChannel& Channel = Section->GetChannel();
			Channel.AddConstantKey(FFrameNumber(10000), 1.f);
			Channel.AddConstantKey(FFrameNumber(20000), 2.f);

			const TMovieSceneChannelHandle<FMovieSceneFloatChannel> Handle = Section->GetChannelProxy().MakeHandle<FMovieSceneFloatChannel>(0);
			const FSequencerScriptingRange TickRange = FSequencerScriptingRange::FromNative(Channel.ComputeEffectiveRange(), FFrameRate(24000, 1));
			UE::SequencerScripting::Tests::FFloatChannelImpl::TransformKeysInChannel(Handle, Sequence.Get(), Section, FFrameNumber(5), 1.0, FFrameNumber(0), TickRange, EMovieSceneTimeUnit::DisplayRate);

			const TArrayView<const FFrameNumber> Times = Channel.GetData().GetTimes();
			if (TestEqual(TEXT("Both keys kept"), Times.Num(), 2))
			{
				// Five display frames are 5000 ticks; both keys are inside the computed range, so both move.
				TestEqual(TEXT("First key moved"), Times[0].Value, 15000);
				TestEqual(TEXT("Second key moved"), Times[1].Value, 25000);
			}
		});

		It("moves no keys for an empty range", [this]()
		{
			UMovieSceneFloatTrack* Track = Sequence->GetMovieScene()->AddTrack<UMovieSceneFloatTrack>();
			UMovieSceneFloatSection* Section = CastChecked<UMovieSceneFloatSection>(Track->CreateNewSection());
			Track->AddSection(*Section);
			UMovieSceneSectionExtensions::SetRange(Section, 0, 100);
			FMovieSceneFloatChannel& Channel = Section->GetChannel();
			Channel.AddConstantKey(FFrameNumber(10000), 1.f);

			FSequencerScriptingRange EmptyRange;
			USequencerScriptingRangeExtensions::SetStartFrame(EmptyRange, 20);
			USequencerScriptingRangeExtensions::SetEndFrame(EmptyRange, 20);

			const TMovieSceneChannelHandle<FMovieSceneFloatChannel> Handle = Section->GetChannelProxy().MakeHandle<FMovieSceneFloatChannel>(0);
			UE::SequencerScripting::Tests::FFloatChannelImpl::TransformKeysInChannel(Handle, Sequence.Get(), Section, FFrameNumber(5), 1.0, FFrameNumber(0), EmptyRange, EMovieSceneTimeUnit::DisplayRate);

			const TArrayView<const FFrameNumber> Times = Channel.GetData().GetTimes();
			if (TestEqual(TEXT("Key kept"), Times.Num(), 1))
			{
				TestEqual(TEXT("Key not moved"), Times[0].Value, 10000);
			}
		});

		It("converts seconds only for ranges with a frame rate", [this]()
		{
			FSequencerScriptingRange ScriptRange;
			TArray<FString> Errors = UE::SequencerScripting::Tests::CaptureScriptErrors([&ScriptRange]()
			{
				USequencerScriptingRangeExtensions::GetStartSeconds(ScriptRange);
				USequencerScriptingRangeExtensions::GetEndSeconds(ScriptRange);
			});
			TestEqual(TEXT("Seconds need a frame rate"), Errors.Num(), 2);
			TestTrue(TEXT("Frame rate errors"), UE::SequencerScripting::Tests::AllErrorsContain(Errors, TEXT("has no frame rate")));

			USequencerScriptingRangeExtensions::SetStartSeconds(ScriptRange, 1.5f);
			USequencerScriptingRangeExtensions::SetEndSeconds(ScriptRange, 2.f);
			TestTrue(TEXT("Seconds give the range a frame rate"), ScriptRange.HasFrameRate());
			TestEqual(TEXT("Start seconds round trip"), USequencerScriptingRangeExtensions::GetStartSeconds(ScriptRange), 1.5f, 0.0001f);
			TestEqual(TEXT("End seconds round trip"), USequencerScriptingRangeExtensions::GetEndSeconds(ScriptRange), 2.f, 0.0001f);
		});
	});

	Describe("Parameter section keys", [this]()
	{
		It("records a new parameter key in the caller's transaction and refuses keys on a locked section", [this]()
		{
			if (!TestTrue(TEXT("No active transaction"), GEditor->Trans && !GEditor->Trans->IsActive() && !GIsTransacting))
			{
				return;
			}
			UMovieSceneParameterSection* Section = NewObject<UMovieSceneParameterSection>(Sequence->GetMovieScene(), NAME_None, RF_Transactional);

			Section->SetIsLocked(true);
			const TArray<FString> Errors = UE::SequencerScripting::Tests::CaptureScriptErrors([Section]()
			{
				Section->AddScalarParameterKey(TEXT("Locked"), FFrameNumber(0), 1.f);
			});
			TestTrue(TEXT("Locked section raises"), UE::SequencerScripting::Tests::IsSingleError(Errors, TEXT("locked or read-only section")));
			TSet<FName> Names;
			Section->GetParameterNames(Names);
			TestTrue(TEXT("No key on a locked section"), Names.IsEmpty());

			AddExpectedMessagePlain(TEXT("Cannot add a parameter key to locked or read-only section"), ELogVerbosity::Warning);
			Section->AddScalarParameterKey(TEXT("Native"), FFrameNumber(0), 1.f);
			Section->GetParameterNames(Names);
			TestTrue(TEXT("No key from a native caller on a locked section"), Names.IsEmpty());
			Section->SetIsLocked(false);

			// Keeps the original undo buffer referenced while the guard swaps it out.
			const TStrongObjectPtr<UTransactor> OriginalBuffer(GEditor->Trans.Get());
			const TStrongObjectPtr<UTransBuffer> TestBuffer(NewObject<UTransBuffer>(GetTransientPackage()));
			TestBuffer->Initialize(1024 * 1024);
			TGuardValue<TObjectPtr<UTransactor>> BufferGuard(GEditor->Trans, TestBuffer.Get());
			{
				FScopedTransaction Transaction(NSLOCTEXT("MovieSceneChannelScriptingTests", "AddParameterKey", "Add parameter key"));
				Section->AddScalarParameterKey(TEXT("Opacity"), FFrameNumber(0), 0.5f);
			}
			Names.Reset();
			Section->GetParameterNames(Names);
			TestTrue(TEXT("Key added"), Names.Contains(TEXT("Opacity")));
			TestEqual(TEXT("Proxy has the added channel"), Section->GetChannelProxy().GetChannels<FMovieSceneFloatChannel>().Num(), 1);
			TestTrue(TEXT("Undo"), GEditor->UndoTransaction());
			Names.Reset();
			Section->GetParameterNames(Names);
			TestFalse(TEXT("Key undone"), Names.Contains(TEXT("Opacity")));
			// Undo reloads the section, which rebuilds its channel proxy from the restored arrays.
			TestEqual(TEXT("Proxy rebuilt on undo"), Section->GetChannelProxy().GetChannels<FMovieSceneFloatChannel>().Num(), 0);
		});
	});
}

#endif
