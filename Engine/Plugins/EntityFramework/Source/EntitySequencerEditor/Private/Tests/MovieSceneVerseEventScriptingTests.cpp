// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Scripting/MovieSceneScriptingVerseEvent.h"
#include "Scripting/MovieSceneVerseEventSectionExtensions.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "ExtensionLibraries/MovieSceneSectionExtensions.h"
#include "KeysAndChannels/MovieSceneScriptingByte.h"
#include "LevelSequence.h"
#include "Misc/AutomationTest.h"
#include "MovieScene.h"
#include "Sections/MovieSceneVerseEventSection.h"
#include "ToolsetCore/ToolsetProvider.h"
#include "Tracks/MovieSceneVerseEventTrack.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectIterator.h"
#include "VerseEventEndpoints.h"

namespace UE::EntitySequencerEditor::Tests
{
	/** Returns the first loaded Verse class with a function a Verse event key can call, or null when none is loaded. */
	UVerseClass* FindVerseClassWithEndpoint()
	{
		for (TObjectIterator<UVerseClass> It; It; ++It)
		{
			bool bHasEndpoint = false;
			ForEachVerseEventEndpoint(**It,
				[&bHasEndpoint](const FVerseFunctionDescriptor&)
				{
					bHasEndpoint = true;
					return false;
				});
			if (bHasEndpoint)
			{
				return *It;
			}
		}
		return nullptr;
	}

	UMovieSceneVerseEventSection* AddVerseEventSection(UMovieScene* MovieScene, const FGuid& Binding)
	{
		UMovieSceneVerseEventTrack* Track = Binding.IsValid()
			? MovieScene->AddTrack<UMovieSceneVerseEventTrack>(Binding)
			: MovieScene->AddTrack<UMovieSceneVerseEventTrack>();
		UMovieSceneVerseEventSection* Section = Cast<UMovieSceneVerseEventSection>(Track->CreateNewSection());
		Track->AddSection(*Section);
		return Section;
	}

	UMovieSceneScriptingVerseEventChannel* GetVerseEventChannel(UMovieSceneSection* Section)
	{
		TArray<UMovieSceneScriptingChannel*> Channels = UMovieSceneSectionExtensions::GetChannelsByType(Section, UMovieSceneScriptingVerseEventChannel::StaticClass());
		return Channels.Num() == 1 ? Cast<UMovieSceneScriptingVerseEventChannel>(Channels[0]) : nullptr;
	}
}

BEGIN_DEFINE_SPEC(FMovieSceneVerseEventScriptingSpec, "SequencerScripting.VerseEvent",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	TStrongObjectPtr<ULevelSequence> Sequence;
	TStrongObjectPtr<UMovieSceneVerseEventSection> RootSection;
END_DEFINE_SPEC(FMovieSceneVerseEventScriptingSpec)

void FMovieSceneVerseEventScriptingSpec::Define()
{
	using namespace UE::EntitySequencerEditor::Tests;

	BeforeEach([this]()
	{
		// FFrame::KismetExecutionMessage also logs the (empty) script call stack when called from native code.
		AddExpectedErrorPlain(TEXT("Script call stack"), EAutomationExpectedErrorFlags::Contains, -1);
		Sequence.Reset(NewObject<ULevelSequence>(GetTransientPackage(), NAME_None, RF_Transactional));
		Sequence->Initialize();
		RootSection.Reset(AddVerseEventSection(Sequence->GetMovieScene(), FGuid()));
	});

	AfterEach([this]()
	{
		RootSection.Reset();
		Sequence.Reset();
	});

	It("exposes the Verse event channel through the section's channel queries", [this]()
	{
		TArray<UMovieSceneScriptingChannel*> AllChannels = UMovieSceneSectionExtensions::GetAllChannels(RootSection.Get());
		TestEqual(TEXT("GetAllChannels count"), AllChannels.Num(), 1);
		TestTrue(TEXT("GetAllChannels type"), AllChannels.Num() == 1 && AllChannels[0]->IsA<UMovieSceneScriptingVerseEventChannel>());
		TestNotNull(TEXT("GetChannelsByType"), GetVerseEventChannel(RootSection.Get()));
		TestEqual(TEXT("Other channel types stay empty"), UMovieSceneSectionExtensions::GetChannelsByType(RootSection.Get(), UMovieSceneScriptingByteChannel::StaticClass()).Num(), 0);
	});

	It("adds, retimes and removes unbound keys on a root track, and rejects endpoints it has none of", [this]()
	{
		UMovieSceneScriptingVerseEventChannel* Channel = GetVerseEventChannel(RootSection.Get());
		if (!TestNotNull(TEXT("Channel"), Channel))
		{
			return;
		}

		TestEqual(TEXT("Root track has no endpoints"), Channel->GetAvailableEndpoints().Num(), 0);

		UMovieSceneScriptingVerseEventKey* Key = Channel->AddKey(FFrameNumber(10), NAME_None);
		if (!TestNotNull(TEXT("Unbound key"), Key))
		{
			return;
		}
		TestEqual(TEXT("Key time"), Key->GetTime().FrameNumber, FFrameNumber(10));
		TestTrue(TEXT("Key is unbound"), Key->GetEndpoint().DisplayName.IsNone() && Key->GetEndpoint().MangledName.IsNone());

		Key->SetTime(FFrameNumber(20));
		TestEqual(TEXT("Retimed key"), Key->GetTime().FrameNumber, FFrameNumber(20));

		AddExpectedErrorPlain(TEXT("the track is not bound to an object with a Verse class"), EAutomationExpectedErrorFlags::Contains, 2);
		TestNull(TEXT("Unknown endpoint key"), Channel->AddKey(FFrameNumber(30), TEXT("NotAnEndpoint")));
		Key->SetEndpoint(TEXT("NotAnEndpoint"));
		TestEqual(TEXT("Rejected calls add no keys"), Channel->GetKeys().Num(), 1);
		TestEqual(TEXT("GetNumKeys counts the key"), Channel->GetNumKeys(), 1);

		Channel->RemoveKey(Key);
		TestEqual(TEXT("Removed key"), Channel->GetKeys().Num(), 0);
	});

	It("edits keys by index through the toolset", [this]()
	{
		UMovieSceneVerseEventSection* Section = RootSection.Get();
		TestEqual(TEXT("First key index"), UMovieSceneVerseEventSectionExtensions::AddVerseEventKey(Section, FFrameNumber(20), NAME_None), 0);
		TestEqual(TEXT("Earlier key index"), UMovieSceneVerseEventSectionExtensions::AddVerseEventKey(Section, FFrameNumber(10), NAME_None), 0);

		TArray<FMovieSceneScriptingVerseEventKeyInfo> Keys = UMovieSceneVerseEventSectionExtensions::GetVerseEventKeys(Section);
		if (TestEqual(TEXT("Key count"), Keys.Num(), 2))
		{
			TestEqual(TEXT("Keys in time order"), Keys[0].Time.FrameNumber, FFrameNumber(10));
			TestEqual(TEXT("Display rate time"), Keys[1].Time.FrameNumber, FFrameNumber(20));
		}

		const FFrameRate TickResolution = Sequence->GetMovieScene()->GetTickResolution();
		const FFrameRate DisplayRate = Sequence->GetMovieScene()->GetDisplayRate();
		Keys = UMovieSceneVerseEventSectionExtensions::GetVerseEventKeys(Section, EMovieSceneTimeUnit::TickResolution);
		TestEqual(TEXT("Tick resolution time"), Keys[0].Time.FrameNumber, FFrameRate::TransformTime(FFrameNumber(10), DisplayRate, TickResolution).RoundToFrame());

		AddExpectedErrorPlain(TEXT("Key index 2 is out of range; the section has 2 keys"), EAutomationExpectedErrorFlags::Contains, 2);
		UMovieSceneVerseEventSectionExtensions::RemoveVerseEventKey(Section, 2);
		UMovieSceneVerseEventSectionExtensions::SetVerseEventKeyEndpoint(Section, 2, NAME_None);

		UMovieSceneVerseEventSectionExtensions::RemoveVerseEventKey(Section, 0);
		Keys = UMovieSceneVerseEventSectionExtensions::GetVerseEventKeys(Section);
		TestTrue(TEXT("Remaining key"), Keys.Num() == 1 && Keys[0].Time.FrameNumber == FFrameNumber(20));
	});

	It("lists and binds the endpoints of a Verse class binding", [this]()
	{
		UVerseClass* VerseClass = FindVerseClassWithEndpoint();
		if (!TestNotNull(TEXT("A loaded Verse class with a gameplay-callable function"), VerseClass))
		{
			return;
		}
		AddInfo(FString::Printf(TEXT("Binding Verse class %s"), *VerseClass->GetPathName()));

		UMovieScene* MovieScene = Sequence->GetMovieScene();
		const FGuid Binding = MovieScene->AddPossessable(TEXT("Verse object"), VerseClass);
		UMovieSceneVerseEventSection* Section = AddVerseEventSection(MovieScene, Binding);

		TArray<FMovieSceneScriptingVerseEndpoint> Endpoints = UMovieSceneVerseEventSectionExtensions::GetVerseEndpoints(Section);
		if (!TestTrue(TEXT("Endpoints"), Endpoints.Num() > 0))
		{
			return;
		}
		const FMovieSceneScriptingVerseEndpoint& Endpoint = Endpoints[0];
		TestFalse(TEXT("Display name"), Endpoint.DisplayName.IsNone());
		TestFalse(TEXT("Mangled name"), Endpoint.MangledName.IsNone());

		UMovieSceneScriptingVerseEventChannel* Channel = GetVerseEventChannel(Section);
		if (!TestNotNull(TEXT("Channel"), Channel))
		{
			return;
		}
		TestEqual(TEXT("Channel endpoints match the toolset"), Channel->GetAvailableEndpoints().Num(), Endpoints.Num());

		UMovieSceneScriptingVerseEventKey* Key = Channel->AddKey(FFrameNumber(5), Endpoint.DisplayName);
		if (!TestNotNull(TEXT("Key bound by display name"), Key))
		{
			return;
		}
		const FMovieSceneVerseEventPayload& Payload = Section->GetEventChannel().GetData().GetValues()[0];
		TestEqual(TEXT("Payload display name"), Payload.EventDisplayName, Endpoint.DisplayName);
		TestEqual(TEXT("Payload mangled name"), Payload.EventMangledName, Endpoint.MangledName);
		TestTrue(TEXT("Payload owner class"), Payload.EventOwnerClass == Endpoint.OwnerClass);

		Key->SetEndpoint(NAME_None);
		TestTrue(TEXT("Unbound"), Key->GetEndpoint().MangledName.IsNone());

		Key->SetEndpoint(Endpoint.MangledName);
		TestEqual(TEXT("Bound by mangled name"), Key->GetEndpoint().DisplayName, Endpoint.DisplayName);

		AddExpectedErrorPlain(TEXT("is not a Verse endpoint of the bound object. Available endpoints:"), EAutomationExpectedErrorFlags::Contains, 2);
		Key->SetEndpoint(TEXT("NotAnEndpoint"));
		TestEqual(TEXT("Rejected endpoint leaves the key"), Key->GetEndpoint().DisplayName, Endpoint.DisplayName);
		TestEqual(TEXT("Toolset rejects unknown endpoints"), UMovieSceneVerseEventSectionExtensions::AddVerseEventKey(Section, FFrameNumber(6), TEXT("NotAnEndpoint")), INDEX_NONE);

		UMovieSceneVerseEventSectionExtensions::SetVerseEventKeyEndpoint(Section, 0, NAME_None);
		TestTrue(TEXT("Toolset unbinds"), UMovieSceneVerseEventSectionExtensions::GetVerseEventKeys(Section)[0].Endpoint.DisplayName.IsNone());
	});

	It("registers every toolset function as AI callable with the right access mode", [this]()
	{
		const TSet<FName> Reads = { "GetVerseEndpoints", "GetVerseEventKeys" };
		const TSet<FName> Writes = { "AddVerseEventKey", "SetVerseEventKeyEndpoint", "RemoveVerseEventKey" };
		UClass* Provider = UMovieSceneVerseEventSectionExtensions::StaticClass();
		TestTrue(TEXT("Provider interface"), Provider->ImplementsInterface(UToolsetProvider::StaticClass()));
		int32 Count = 0;
		for (TFieldIterator<UFunction> Function(Provider, EFieldIteratorFlags::ExcludeSuper); Function; ++Function)
		{
			const FName Name = Function->GetFName();
			TestTrue(FString::Printf(TEXT("Known: %s"), *Name.ToString()), Reads.Contains(Name) || Writes.Contains(Name));
			TestTrue(FString::Printf(TEXT("AI callable: %s"), *Name.ToString()), Function->HasMetaData("AICallable"));
			TestTrue(FString::Printf(TEXT("Python callable: %s"), *Name.ToString()), Function->HasMetaData("PythonCallable"));
			TestFalse(FString::Printf(TEXT("Not Blueprint callable: %s"), *Name.ToString()), Function->HasAnyFunctionFlags(FUNC_BlueprintCallable));
			TestEqual(FString::Printf(TEXT("Access mode: %s"), *Name.ToString()), Function->GetMetaData("AIAccessMode"),
				Reads.Contains(Name) ? FString(TEXT("Read")) : FString(TEXT("Write")));
			++Count;
		}
		TestEqual(TEXT("Function count"), Count, Reads.Num() + Writes.Num());
	});

	It("exposes the channel and key to Python without growing the Blueprint surface", [this]()
	{
		for (UClass* Class : { UMovieSceneScriptingVerseEventChannel::StaticClass(), UMovieSceneScriptingVerseEventKey::StaticClass() })
		{
			int32 Count = 0;
			for (TFieldIterator<UFunction> Function(Class, EFieldIteratorFlags::ExcludeSuper); Function; ++Function)
			{
				const FString Name = FString::Printf(TEXT("%s.%s"), *Class->GetName(), *Function->GetName());
				TestTrue(FString::Printf(TEXT("Python callable: %s"), *Name), Function->HasMetaData("PythonCallable"));
				TestFalse(FString::Printf(TEXT("Not Blueprint callable: %s"), *Name), Function->HasAnyFunctionFlags(FUNC_BlueprintCallable));
				++Count;
			}
			TestTrue(FString::Printf(TEXT("Has functions: %s"), *Class->GetName()), Count > 0);
		}
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
