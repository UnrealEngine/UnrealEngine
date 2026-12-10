// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetToolsModule.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "CQTest.h"
#include "Editor.h"
#include "IAssetTools.h"
#include "Misc/Guid.h"
#include "Misc/NamePermissionList.h"
#include "Misc/ScopeExit.h"
#include "ObjectTools.h"
#include "StandardActions/SubsonicAction_ControlBusMix.h"
#include "StandardActions/SubsonicAction_GeneratorSource.h"
#include "StructUtils/PropertyBag.h"
#include "SubsonicAudioHandleTypes.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionEditorSubsystem.h"
#include "SubsonicEventCollectionObjects.h"
#include "Tests/SubsonicEditorTestTransactions.h"
#include "UObject/Package.h"


namespace UE::Subsonic::Editor::Test
{
	namespace EventCollectionEditorSubsystemAudioHandlesTestPrivate
	{
		const FName PlayEventName = "Play";
		const FName MusicName = "Music";
		const FName FootstepsName = "Footsteps";
		const FName LoudTag = "Loud";
		const FName CombatTag = "Combat";
		const FName PermissionOwner = "SubsonicEventCollectionEditorSubsystemAudioHandlesTest";
		const TCHAR* TestFolder = TEXT("/Game/SubsonicEventCollectionEditorSubsystemAudioHandlesTest");

		// Transactional; Modify records nothing without it.
		USubsonicEventCollection* MakeCollection()
		{
			return NewObject<USubsonicEventCollection>(GetTransientPackage(), NAME_None, RF_Transactional);
		}

		// The audio handle type a Play Source plays on.
		const UScriptStruct* GetSourceHandleType()
		{
			const TArray<AudioHandleTypes::FAudioHandleSlot> Slots = AudioHandleTypes::FindAudioHandleSlots(*FSubsonicEventAction_GeneratorSourcePlay::StaticStruct());
			return Slots.IsEmpty() ? nullptr : Slots[0].HandleType;
		}

		// A collection whose Play event plays a Play Source on HandleName, which the collection then declares.
		USubsonicEventCollection* MakeCollectionWithHandle(USubsonicEventCollectionEditorSubsystem& Subsystem, FName HandleName)
		{
			USubsonicEventCollection* Collection = MakeCollection();
			Subsystem.AddEvent(Collection, PlayEventName);
			Subsystem.AddAction(Collection, PlayEventName, FSubsonicEventAction_GeneratorSourcePlay::StaticStruct());
			Subsystem.SetActionAudioHandle(Collection, PlayEventName, 0, HandleName.ToString());
			return Collection;
		}

		const FSubsonicAudioHandleDescription* FindHandle(const FSubsonicEventCollectionDescription& Description, FName Name)
		{
			return Description.AudioHandles.FindByPredicate([Name](const FSubsonicAudioHandleDescription& Handle) { return Handle.Name == Name; });
		}

		// A copy of the audio handle Name as DescribeEventCollection reports it; unset when there is none.
		TOptional<FSubsonicAudioHandleDescription> DescribeHandle(USubsonicEventCollectionEditorSubsystem& Subsystem, USubsonicEventCollection* Collection, FName Name)
		{
			const FSubsonicEventCollectionDescription Description = Subsystem.DescribeEventCollection(Collection);
			const FSubsonicAudioHandleDescription* Handle = FindHandle(Description, Name);
			return Handle ? TOptional<FSubsonicAudioHandleDescription>(*Handle) : TOptional<FSubsonicAudioHandleDescription>();
		}

		// The audio handle the Play event's first action names.
		FName GetPlayHandleName(USubsonicEventCollectionEditorSubsystem& Subsystem, USubsonicEventCollection* Collection)
		{
			const FSubsonicEventCollectionDescription Description = Subsystem.DescribeEventCollection(Collection);
			const FSubsonicEventDescription* Play = Description.Events.FindByPredicate([](const FSubsonicEventDescription& Event) { return Event.Name == PlayEventName; });
			const bool bHasSlot = Play && !Play->Actions.IsEmpty() && !Play->Actions[0].AudioHandles.IsEmpty();
			return bHasSlot ? Play->Actions[0].AudioHandles[0].HandleName : NAME_None;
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
	} // namespace EventCollectionEditorSubsystemAudioHandlesTestPrivate

	TEST_CLASS_WITH_FLAGS(EventCollectionEditorSubsystemAudioHandlesTest, "Audio.Subsonic.Editor",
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

		TEST_METHOD(DescribeListsOwnAndInheritedAudioHandles)
		{
			using namespace EventCollectionEditorSubsystemAudioHandlesTestPrivate;

			USubsonicEventCollection* Parent = MakeCollectionWithHandle(*Subsystem, MusicName);
			Subsystem->SetAudioHandleTags(Parent, MusicName, { LoudTag });
			Subsystem->SetAudioHandleDescription(Parent, MusicName, INVTEXT("Plays the score"));

			USubsonicEventCollection* Child = MakeCollectionWithHandle(*Subsystem, FootstepsName);
			Subsystem->AddParent(Child, Parent);

			const FSubsonicEventCollectionDescription Description = Subsystem->DescribeEventCollection(Child);
			ASSERT_THAT(AreEqual(2, Description.AudioHandles.Num()));
			ASSERT_THAT(AreEqual(FootstepsName, Description.AudioHandles[0].Name));
			ASSERT_THAT(AreEqual(MusicName, Description.AudioHandles[1].Name));

			const FSubsonicAudioHandleDescription& Footsteps = Description.AudioHandles[0];
			ASSERT_THAT(IsTrue(Footsteps.bIsLocal));
			ASSERT_THAT(IsTrue(Footsteps.DeclaredBy.IsEmpty()));
			ASSERT_THAT(IsTrue(Footsteps.HandleType.Get() == GetSourceHandleType()));

			const FSubsonicAudioHandleDescription& Music = Description.AudioHandles[1];
			ASSERT_THAT(IsFalse(Music.bIsLocal));
			ASSERT_THAT(IsTrue(Music.DeclaredBy.Contains(Parent->GetName())));
			ASSERT_THAT(IsTrue(Music.Tags == TArray<FName>{ LoudTag }));
			ASSERT_THAT(AreEqual(FString(TEXT("Plays the score")), Music.Description.ToString()));

			// Audio handles are no longer listed among the parameters.
			ASSERT_THAT(IsNull(Description.Parameters.FindByPredicate([](const FSubsonicParameterDescription& Parameter) { return Parameter.Name == FootstepsName; })));
		}

		TEST_METHOD(TagsAndDescriptionMatchTheEditorsRowsAndUndo)
		{
			using namespace EventCollectionEditorSubsystemAudioHandlesTestPrivate;

			USubsonicEventCollection* Scripted = MakeCollectionWithHandle(*Subsystem, MusicName);
			USubsonicEventCollection* Edited = MakeCollectionWithHandle(*Subsystem, MusicName);
			const int32 TransactionCount = TransactionBuffer->GetUndoableTransactionCount();

			// Repeats and case variants collapse, and the list is sorted.
			const TArray<FName> Tags = { LoudTag, CombatTag, "loud", NAME_None };
			Subsystem->SetAudioHandleTags(Scripted, MusicName, Tags);
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer->GetUndoableTransactionCount()));
			ASSERT_THAT(IsTrue(AudioHandleTypes::SetHandleTags(*Edited, MusicName, Tags)));
			TOptional<FSubsonicAudioHandleDescription> ScriptedMusic = DescribeHandle(*Subsystem, Scripted, MusicName);
			TOptional<FSubsonicAudioHandleDescription> EditedMusic = DescribeHandle(*Subsystem, Edited, MusicName);
			ASSERT_THAT(IsTrue(ScriptedMusic.IsSet()));
			ASSERT_THAT(IsTrue(EditedMusic.IsSet()));
			ASSERT_THAT(IsTrue(ScriptedMusic->Tags == EditedMusic->Tags));
			ASSERT_THAT(IsTrue(ScriptedMusic->Tags == (TArray<FName>{ CombatTag, LoudTag })));

			// The same tags again change nothing and make no transaction.
			const int32 TaggedCount = TransactionBuffer->GetUndoableTransactionCount();
			ASSERT_THAT(AreEqual(TransactionCount + 2, TaggedCount));
			Subsystem->SetAudioHandleTags(Scripted, MusicName, { LoudTag, CombatTag });
			ASSERT_THAT(AreEqual(TaggedCount, TransactionBuffer->GetUndoableTransactionCount()));

			Subsystem->SetAudioHandleDescription(Scripted, MusicName, INVTEXT("Plays the score"));
			ASSERT_THAT(IsTrue(AudioHandleTypes::SetHandleDescription(*Edited, MusicName, INVTEXT("Plays the score"))));
			ASSERT_THAT(AreEqual(TaggedCount + 2, TransactionBuffer->GetUndoableTransactionCount()));
			ScriptedMusic = DescribeHandle(*Subsystem, Scripted, MusicName);
			EditedMusic = DescribeHandle(*Subsystem, Edited, MusicName);
			ASSERT_THAT(IsTrue(ScriptedMusic.IsSet()));
			ASSERT_THAT(IsTrue(EditedMusic.IsSet()));
			ASSERT_THAT(AreEqual(EditedMusic->Description.ToString(), ScriptedMusic->Description.ToString()));
			Subsystem->SetAudioHandleDescription(Scripted, MusicName, INVTEXT("Plays the score"));
			ASSERT_THAT(AreEqual(TaggedCount + 2, TransactionBuffer->GetUndoableTransactionCount()));

			// Matches CollectTagsInUse.
			ASSERT_THAT(IsTrue(Subsystem->GetAudioHandleTagsInUse(Scripted) == AudioHandleTypes::CollectTagsInUse(*Scripted)));
			ASSERT_THAT(IsTrue(Subsystem->GetAudioHandleTagsInUse(Scripted).Contains(CombatTag)));

			// The editor's edits follow the script's on the buffer: undo both descriptions and the editor's tags, then the script's tags.
			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			ScriptedMusic = DescribeHandle(*Subsystem, Scripted, MusicName);
			ASSERT_THAT(IsTrue(ScriptedMusic.IsSet()));
			ASSERT_THAT(IsTrue(ScriptedMusic->Description.IsEmpty()));
			ASSERT_THAT(IsFalse(ScriptedMusic->Tags.IsEmpty()));
			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			ScriptedMusic = DescribeHandle(*Subsystem, Scripted, MusicName);
			ASSERT_THAT(IsTrue(ScriptedMusic.IsSet()));
			ASSERT_THAT(IsTrue(ScriptedMusic->Tags.IsEmpty()));
			ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
			ScriptedMusic = DescribeHandle(*Subsystem, Scripted, MusicName);
			ASSERT_THAT(IsTrue(ScriptedMusic.IsSet()));
			ASSERT_THAT(IsTrue(ScriptedMusic->Tags == (TArray<FName>{ CombatTag, LoudTag })));
		}

		TEST_METHOD(TagAndDescriptionEditsRefuseInheritedMissingAndBlankInput)
		{
			using namespace EventCollectionEditorSubsystemAudioHandlesTestPrivate;

			USubsonicEventCollection* Parent = MakeCollectionWithHandle(*Subsystem, MusicName);
			USubsonicEventCollection* Child = MakeCollection();
			Subsystem->AddParent(Child, Parent);
			Subsystem->AddEvent(Child, PlayEventName);

			FString Error = CaptureError(*TestRunner, TEXT("SetAudioHandleTags: audio handle 'Music' is inherited from"), [this, Child]()
			{
				Subsystem->SetAudioHandleTags(Child, MusicName, { LoudTag });
			});
			ASSERT_THAT(IsTrue(Error.Contains(Parent->GetName())));
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("call SetAudioHandleTags on"))));

			Error = CaptureError(*TestRunner, TEXT("SetAudioHandleDescription: audio handle 'Music' is inherited from"), [this, Child]()
			{
				Subsystem->SetAudioHandleDescription(Child, MusicName, INVTEXT("Child score"));
			});
			ASSERT_THAT(IsTrue(Error.Contains(Parent->GetName())));

			Error = CaptureError(*TestRunner, TEXT("has no audio handle 'Ambience'"), [this, Parent]()
			{
				Subsystem->SetAudioHandleTags(Parent, "Ambience", { LoudTag });
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("see AudioHandles in DescribeEventCollection"))));

			// An event is no audio handle.
			Error = CaptureError(*TestRunner, TEXT("has no audio handle 'Play'"), [this, Parent]()
			{
				Subsystem->SetAudioHandleDescription(Parent, PlayEventName, INVTEXT("Plays"));
			});
			ASSERT_THAT(IsFalse(Error.IsEmpty()));

			Error = CaptureError(*TestRunner, TEXT("SetAudioHandleTags: Name must not be None"), [this, Parent]()
			{
				Subsystem->SetAudioHandleTags(Parent, NAME_None, { LoudTag });
			});
			ASSERT_THAT(IsFalse(Error.IsEmpty()));

			Error = CaptureError(*TestRunner, TEXT("SetAudioHandleDescription: Name must not be None"), [this, Parent]()
			{
				Subsystem->SetAudioHandleDescription(Parent, NAME_None, INVTEXT("Plays"));
			});
			ASSERT_THAT(IsFalse(Error.IsEmpty()));

			Error = CaptureError(*TestRunner, TEXT("can't tag with ' ': a tag must not be blank; leave it out instead"), [this, Parent]()
			{
				Subsystem->SetAudioHandleTags(Parent, MusicName, { LoudTag, FName(TEXT(" ")) });
			});
			ASSERT_THAT(IsFalse(Error.IsEmpty()));
			Error = CaptureError(*TestRunner, TEXT("can't tag with ' None '"), [this, Parent]()
			{
				Subsystem->SetAudioHandleTags(Parent, MusicName, { FName(TEXT(" None ")) });
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("cannot be used as a name"))));
			const TOptional<FSubsonicAudioHandleDescription> Music = DescribeHandle(*Subsystem, Parent, MusicName);
			ASSERT_THAT(IsTrue(Music.IsSet()));
			ASSERT_THAT(IsTrue(Music->Tags.IsEmpty()));

			Error = CaptureError(*TestRunner, TEXT("SetAudioHandleTags: Collection must not be null"), [this]()
			{
				Subsystem->SetAudioHandleTags(nullptr, MusicName, { LoudTag });
			});
			ASSERT_THAT(IsFalse(Error.IsEmpty()));

			Error = CaptureError(*TestRunner, TEXT("SetAudioHandleDescription: Collection must not be null"), [this]()
			{
				Subsystem->SetAudioHandleDescription(nullptr, MusicName, INVTEXT("Plays"));
			});
			ASSERT_THAT(IsFalse(Error.IsEmpty()));

			Error = CaptureError(*TestRunner, TEXT("GetAudioHandleTagsInUse: Collection must not be null"), [this]()
			{
				Subsystem->GetAudioHandleTagsInUse(nullptr);
			});
			ASSERT_THAT(IsFalse(Error.IsEmpty()));
		}

		TEST_METHOD(RenameAudioHandleMatchesTheEditorsRenameAndUndoes)
		{
			using namespace EventCollectionEditorSubsystemAudioHandlesTestPrivate;

			const UScriptStruct* HandleType = GetSourceHandleType();
			ASSERT_THAT(IsNotNull(HandleType));
			USubsonicEventCollection* Scripted = MakeCollectionWithHandle(*Subsystem, MusicName);
			USubsonicEventCollection* Edited = MakeCollectionWithHandle(*Subsystem, MusicName);
			Subsystem->SetAudioHandleTags(Scripted, MusicName, { LoudTag });
			Subsystem->SetAudioHandleDescription(Scripted, MusicName, INVTEXT("Plays the score"));
			Subsystem->AddAction(Scripted, PlayEventName, FSubsonicEventAction_GeneratorSourcePlay::StaticStruct());
			Subsystem->SetActionAudioHandle(Scripted, PlayEventName, 1, MusicName.ToString());
			const int32 TransactionCount = TransactionBuffer->GetUndoableTransactionCount();

			Subsystem->RenameAudioHandle(Scripted, const_cast<UScriptStruct*>(HandleType), MusicName, TEXT("Score Theme"));
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer->GetUndoableTransactionCount()));
			ASSERT_THAT(IsTrue(AudioHandleTypes::RenameHandle(*Edited, *HandleType, MusicName, AudioHandleTypes::ParseName(TEXT("Score Theme")))));

			// The name is stored as a parameter name; every action using it follows, and it keeps its tags and description.
			const FName RenamedName = "Score_Theme";
			ASSERT_THAT(AreEqual(GetPlayHandleName(*Subsystem, Edited), GetPlayHandleName(*Subsystem, Scripted)));
			ASSERT_THAT(AreEqual(RenamedName, GetPlayHandleName(*Subsystem, Scripted)));
			const FSubsonicEventCollectionDescription Description = Subsystem->DescribeEventCollection(Scripted);
			const FSubsonicEventDescription* Play = Description.Events.FindByPredicate([](const FSubsonicEventDescription& Event) { return Event.Name == PlayEventName; });
			ASSERT_THAT(IsNotNull(Play));
			ASSERT_THAT(AreEqual(2, Play->Actions.Num()));
			ASSERT_THAT(IsFalse(Play->Actions[1].AudioHandles.IsEmpty()));
			ASSERT_THAT(AreEqual(RenamedName, Play->Actions[1].AudioHandles[0].HandleName));
			const FSubsonicAudioHandleDescription* Renamed = FindHandle(Description, RenamedName);
			ASSERT_THAT(IsNotNull(Renamed));
			ASSERT_THAT(IsNull(FindHandle(Description, MusicName)));
			ASSERT_THAT(IsTrue(Renamed->Tags == TArray<FName>{ LoudTag }));
			ASSERT_THAT(AreEqual(FString(TEXT("Plays the score")), Renamed->Description.ToString()));

			// The same name, as stored, changes nothing.
			Subsystem->RenameAudioHandle(Scripted, const_cast<UScriptStruct*>(HandleType), RenamedName, RenamedName.ToString());
			ASSERT_THAT(AreEqual(TransactionCount + 2, TransactionBuffer->GetUndoableTransactionCount()));

			// The editor's rename is on the buffer after the script's.
			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			ASSERT_THAT(AreEqual(MusicName, GetPlayHandleName(*Subsystem, Scripted)));
			ASSERT_THAT(IsTrue(DescribeHandle(*Subsystem, Scripted, MusicName).IsSet()));
			ASSERT_THAT(IsTrue(GEditor->RedoTransaction()));
			ASSERT_THAT(AreEqual(RenamedName, GetPlayHandleName(*Subsystem, Scripted)));
		}

		TEST_METHOD(RenameAudioHandleRefusesWhatTheRenameFieldRefuses)
		{
			using namespace EventCollectionEditorSubsystemAudioHandlesTestPrivate;

			UScriptStruct* HandleType = const_cast<UScriptStruct*>(GetSourceHandleType());
			ASSERT_THAT(IsNotNull(HandleType));
			USubsonicEventCollection* Parent = MakeCollectionWithHandle(*Subsystem, MusicName);
			USubsonicEventCollection* Child = MakeCollectionWithHandle(*Subsystem, FootstepsName);
			Subsystem->AddParent(Child, Parent);
			Subsystem->AddEvent(Child, "Hit");

			FString Error = CaptureError(*TestRunner, TEXT("RenameAudioHandle: audio handle 'Music' is inherited from"), [this, Child, HandleType]()
			{
				Subsystem->RenameAudioHandle(Child, HandleType, MusicName, TEXT("Score"));
			});
			ASSERT_THAT(IsTrue(Error.Contains(Parent->GetName())));

			Error = CaptureError(*TestRunner, TEXT("can't rename 'Footsteps' to 'Hit'"), [this, Child, HandleType]()
			{
				Subsystem->RenameAudioHandle(Child, HandleType, FootstepsName, TEXT("Hit"));
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("names must be unique"))));

			Error = CaptureError(*TestRunner, TEXT("can't rename 'Footsteps' to 'Music'"), [this, Child, HandleType]()
			{
				Subsystem->RenameAudioHandle(Child, HandleType, FootstepsName, MusicName.ToString());
			});
			ASSERT_THAT(IsFalse(Error.IsEmpty()));

			Error = CaptureError(*TestRunner, TEXT("can't rename 'Footsteps' to ' '"), [this, Child, HandleType]()
			{
				Subsystem->RenameAudioHandle(Child, HandleType, FootstepsName, TEXT(" "));
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("must not be blank"))));

			Error = CaptureError(*TestRunner, TEXT("can't rename 'Footsteps' to 'None'"), [this, Child, HandleType]()
			{
				Subsystem->RenameAudioHandle(Child, HandleType, FootstepsName, TEXT("None"));
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("cannot be used as a name"))));

			Error = CaptureError(*TestRunner, TEXT("RenameAudioHandle: 'GeneratorSourcePlayContext' is not an audio handle type"), [this, Child]()
			{
				Subsystem->RenameAudioHandle(Child, FGeneratorSourcePlayContext::StaticStruct(), FootstepsName, TEXT("Steps"));
			});
			ASSERT_THAT(IsFalse(Error.IsEmpty()));

			const TArray<AudioHandleTypes::FAudioHandleSlot> MixSlots = AudioHandleTypes::FindAudioHandleSlots(*FSubsonicEventAction_ControlBusMixActivate::StaticStruct());
			ASSERT_THAT(IsFalse(MixSlots.IsEmpty()));
			UScriptStruct* MixHandleType = const_cast<UScriptStruct*>(MixSlots[0].HandleType);
			ASSERT_THAT(IsFalse(MixHandleType == HandleType));
			Error = CaptureError(*TestRunner, TEXT("RenameAudioHandle: audio handle 'Footsteps' is a"), [this, Child, MixHandleType]()
			{
				Subsystem->RenameAudioHandle(Child, MixHandleType, FootstepsName, TEXT("Steps"));
			});
			ASSERT_THAT(IsTrue(Error.Contains(TEXT("pass its HandleType from AudioHandles in DescribeEventCollection"))));

			Error = CaptureError(*TestRunner, TEXT("RenameAudioHandle: Name must not be None"), [this, Child, HandleType]()
			{
				Subsystem->RenameAudioHandle(Child, HandleType, NAME_None, TEXT("Steps"));
			});
			ASSERT_THAT(IsFalse(Error.IsEmpty()));

			Error = CaptureError(*TestRunner, TEXT("RenameAudioHandle: Collection must not be null"), [this, HandleType]()
			{
				Subsystem->RenameAudioHandle(nullptr, HandleType, FootstepsName, TEXT("Steps"));
			});
			ASSERT_THAT(IsFalse(Error.IsEmpty()));

			ASSERT_THAT(AreEqual(FootstepsName, GetPlayHandleName(*Subsystem, Child)));
		}

		TEST_METHOD(AudioHandleEditsRefuseAReadOnlyCollection)
		{
			using namespace EventCollectionEditorSubsystemAudioHandlesTestPrivate;

			UScriptStruct* HandleType = const_cast<UScriptStruct*>(GetSourceHandleType());
			ASSERT_THAT(IsNotNull(HandleType));
			const FString AssetName = FString::Printf(TEXT("SSC_Test_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Short));
			USubsonicEventCollection* Collection = Subsystem->CreateEventCollection(TestFolder, AssetName);
			ASSERT_THAT(IsNotNull(Collection));
			Subsystem->AddEvent(Collection, PlayEventName);
			Subsystem->AddAction(Collection, PlayEventName, FSubsonicEventAction_GeneratorSourcePlay::StaticStruct());
			Subsystem->SetActionAudioHandle(Collection, PlayEventName, 0, MusicName.ToString());

			IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
			AssetTools.GetWritableFolderPermissionList()->AddDenyListItem(PermissionOwner, TestFolder);
			ON_SCOPE_EXIT
			{
				AssetTools.GetWritableFolderPermissionList()->UnregisterOwner(PermissionOwner);
				ObjectTools::DeleteObjectsUnchecked({ Collection });
			};

			const TArray<TFunction<void()>> Calls = {
				[this, Collection]() { Subsystem->SetAudioHandleTags(Collection, MusicName, { LoudTag }); },
				[this, Collection]() { Subsystem->SetAudioHandleDescription(Collection, MusicName, INVTEXT("Plays")); },
				[this, Collection, HandleType]() { Subsystem->RenameAudioHandle(Collection, HandleType, MusicName, TEXT("Score")); }
			};

			// One pattern for every call, as one that matches several errors claims them all.
			TestRunner->AddExpectedMessagePlain(TEXT("is read-only"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, Calls.Num());
			for (const TFunction<void()>& Call : Calls)
			{
				const FString Error = CaptureRaisedError([&Call]() { Call(); });
				ASSERT_THAT(IsTrue(Error.Contains(TEXT("is read-only"))));
			}

			// Reading still works.
			ASSERT_THAT(IsTrue(Subsystem->GetAudioHandleTagsInUse(Collection).IsEmpty()));
			ASSERT_THAT(AreEqual(MusicName, GetPlayHandleName(*Subsystem, Collection)));
		}
	};
} // namespace UE::Subsonic::Editor::Test
