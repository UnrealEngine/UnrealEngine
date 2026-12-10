// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CQTest.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "StandardActions/SubsonicAction_GeneratorSource.h"
#include "StructUtils/InstancedStruct.h"
#include "SubsonicActionEventViewCustomization.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionObjects.h"
#include "Tests/SubsonicEditorTestTransactions.h"
#include "UObject/Package.h"
#include "Widgets/SNullWidget.h"


namespace UE::Subsonic::Editor::Test
{
	namespace ActionEventViewCustomizationTestPrivate
	{
		const FName TestEventName = "TestEvent";
		const FName OriginalName = "Original";
		const FName EditedName = "Edited";
		const FName PlayHandlePath = GET_MEMBER_NAME_CHECKED(FSubsonicEventAction_GeneratorSourcePlay, Handle);

		class FTestCustomization : public ISubsonicActionEventViewCustomization
		{
		public:
			virtual TSharedRef<SWidget> BuildBody(const FActionEventViewContext& Context) override
			{
				return SNullWidget::NullWidget;
			}
		};

		FOnMakeActionEventViewCustomization MakeTestFactory()
		{
			return FOnMakeActionEventViewCustomization::CreateLambda([]() -> TSharedRef<ISubsonicActionEventViewCustomization>
			{
				return MakeShared<FTestCustomization>();
			});
		}

		// Transactional, as the editor makes every collection it opens; Modify records nothing without it.
		USubsonicEventCollection* MakeCollectionWithPlayAction(Core::FActionHandle& OutActionHandle)
		{
			USubsonicEventCollection* Collection = NewObject<USubsonicEventCollection>(GetTransientPackage(), NAME_None, RF_Transactional);
			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			Definition.AddEvent(TestEventName);

			const Core::FEventHandle EventHandle = { .Collection = Collection->GetHandle(), .EventName = TestEventName };
			if (Core::FSubsonicEventActionDefinition* Action = Definition.AddAction(EventHandle))
			{
				// Constructed through reflection: the action's virtuals are not exported, so a stack
				// instance here would not link.
				TInstancedStruct<Core::FSubsonicEventActionBase> PlayAction;
				PlayAction.InitializeAsScriptStruct(FSubsonicEventAction_GeneratorSourcePlay::StaticStruct());
				PlayAction.GetMutablePtr<FSubsonicEventAction_GeneratorSourcePlay>()->SetAudioHandleName(PlayHandlePath, OriginalName);
				Action->SetAction(MoveTemp(PlayAction));
			}

			OutActionHandle = { .Event = EventHandle, .Index = 0 };
			return Collection;
		}

		FActionEventViewContext MakeContext(USubsonicEventCollection& Collection, const Core::FActionHandle& ActionHandle, int32& OutMutationCount, EActionEventViewMutation& OutLastMutation)
		{
			FActionEventViewContext Context;
			Context.ActionHandle = ActionHandle;
			Context.Collection = &Collection;
			Context.OnMutated = FOnActionEventViewMutated::CreateLambda([&OutMutationCount, &OutLastMutation](const Core::FActionHandle&, EActionEventViewMutation Mutation)
			{
				++OutMutationCount;
				OutLastMutation = Mutation;
			});
			return Context;
		}
	} // namespace ActionEventViewCustomizationTestPrivate

	TEST_CLASS_WITH_FLAGS(ActionEventViewCustomizationTest, "Audio.Subsonic.Editor",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	{
		TEST_METHOD(RegistryResolvesRegisteredStruct)
		{
			using namespace ActionEventViewCustomizationTestPrivate;

			FSubsonicActionEventViewRegistry Registry;
			ASSERT_THAT(IsNull(Registry.MakeCustomization(FSubsonicEventAction_GeneratorSourcePlay::StaticStruct()).Get()));

			Registry.Register(*FSubsonicEventAction_GeneratorSourcePlay::StaticStruct(), MakeTestFactory());
			ASSERT_THAT(IsNotNull(Registry.MakeCustomization(FSubsonicEventAction_GeneratorSourcePlay::StaticStruct()).Get()));

			Registry.Unregister(*FSubsonicEventAction_GeneratorSourcePlay::StaticStruct());
			ASSERT_THAT(IsNull(Registry.MakeCustomization(FSubsonicEventAction_GeneratorSourcePlay::StaticStruct()).Get()));
		}

		TEST_METHOD(RegistryResolvesDerivedStructThroughSuperChain)
		{
			using namespace ActionEventViewCustomizationTestPrivate;

			FSubsonicActionEventViewRegistry Registry;
			Registry.Register(*Core::FSubsonicEventActionBase::StaticStruct(), MakeTestFactory());
			ASSERT_THAT(IsNotNull(Registry.MakeCustomization(FSubsonicEventAction_GeneratorSourcePlay::StaticStruct()).Get()));
			ASSERT_THAT(IsNotNull(Registry.MakeCustomization(FSubsonicEventAction_GeneratorSourceStop::StaticStruct()).Get()));
		}

		TEST_METHOD(RegistryReturnsNullForUnregisteredStruct)
		{
			using namespace ActionEventViewCustomizationTestPrivate;

			// Stop derives from the action base, not from Play, so Play's registration must not cover it.
			FSubsonicActionEventViewRegistry Registry;
			Registry.Register(*FSubsonicEventAction_GeneratorSourcePlay::StaticStruct(), MakeTestFactory());
			ASSERT_THAT(IsNull(Registry.MakeCustomization(FSubsonicEventAction_GeneratorSourceStop::StaticStruct()).Get()));
			ASSERT_THAT(IsNull(Registry.MakeCustomization(nullptr).Get()));
		}

		TEST_METHOD(ScopedEditWritesInOneUndoableTransaction)
		{
			using namespace ActionEventViewCustomizationTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;

			Core::FActionHandle ActionHandle;
			USubsonicEventCollection* Collection = MakeCollectionWithPlayAction(ActionHandle);
			int32 MutationCount = 0;
			EActionEventViewMutation LastMutation = EActionEventViewMutation::Interactive;
			const FActionEventViewContext Context = MakeContext(*Collection, ActionHandle, MutationCount, LastMutation);
			ASSERT_THAT(IsNotNull(Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>()));

			const int32 TransactionCount = TransactionBuffer.GetUndoableTransactionCount();
			{
				FScopedActionEdit Edit(Context, INVTEXT("Rename Play"), EActionEventViewMutation::Value);
				ASSERT_THAT(IsTrue(Edit.IsValid()));
				ASSERT_THAT(IsNull(Edit.GetMutableAction<FSubsonicEventAction_GeneratorSourceStop>()));

				FSubsonicEventAction_GeneratorSourcePlay* PlayAction = Edit.GetMutableAction<FSubsonicEventAction_GeneratorSourcePlay>();
				ASSERT_THAT(IsNotNull(PlayAction));
				PlayAction->SetAudioHandleName(PlayHandlePath, EditedName);
				ASSERT_THAT(AreEqual(0, MutationCount));
			}

			ASSERT_THAT(AreEqual(1, MutationCount));
			ASSERT_THAT(IsTrue(LastMutation == EActionEventViewMutation::Value));
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer.GetUndoableTransactionCount()));
			const FSubsonicEventAction_GeneratorSourcePlay* EditedAction = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(EditedAction));
			ASSERT_THAT(AreEqual(EditedName, EditedAction->GetAudioHandleName(PlayHandlePath)));

			// Undo restores the collection's storage, so the action is resolved again rather than reused.
			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			const FSubsonicEventAction_GeneratorSourcePlay* RestoredAction = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(RestoredAction));
			ASSERT_THAT(AreEqual(OriginalName, RestoredAction->GetAudioHandleName(PlayHandlePath)));
		}

		TEST_METHOD(ScopedEditOpensNothingForUnresolvedHandle)
		{
			using namespace ActionEventViewCustomizationTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;

			Core::FActionHandle ActionHandle;
			USubsonicEventCollection* Collection = MakeCollectionWithPlayAction(ActionHandle);
			ActionHandle.Index = 1;
			int32 MutationCount = 0;
			EActionEventViewMutation LastMutation = EActionEventViewMutation::Interactive;
			const FActionEventViewContext Context = MakeContext(*Collection, ActionHandle, MutationCount, LastMutation);

			const int32 TransactionCount = TransactionBuffer.GetUndoableTransactionCount();
			{
				FScopedActionEdit Edit(Context, INVTEXT("Rename Play"), EActionEventViewMutation::Value);
				ASSERT_THAT(IsFalse(Edit.IsValid()));
				ASSERT_THAT(IsNull(Edit.GetMutableAction<FSubsonicEventAction_GeneratorSourcePlay>()));
			}

			ASSERT_THAT(AreEqual(0, MutationCount));
			ASSERT_THAT(AreEqual(TransactionCount, TransactionBuffer.GetUndoableTransactionCount()));
		}

		TEST_METHOD(ScopedEditOpensNothingForReadOnlyContext)
		{
			using namespace ActionEventViewCustomizationTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;

			Core::FActionHandle ActionHandle;
			USubsonicEventCollection* Collection = MakeCollectionWithPlayAction(ActionHandle);
			int32 MutationCount = 0;
			EActionEventViewMutation LastMutation = EActionEventViewMutation::Interactive;
			FActionEventViewContext Context = MakeContext(*Collection, ActionHandle, MutationCount, LastMutation);
			Context.bIsReadOnly = true;

			const int32 TransactionCount = TransactionBuffer.GetUndoableTransactionCount();
			{
				FScopedActionEdit Edit(Context, INVTEXT("Rename Play"), EActionEventViewMutation::Value);
				ASSERT_THAT(IsFalse(Edit.IsValid()));
				ASSERT_THAT(IsNull(Edit.GetMutableAction<FSubsonicEventAction_GeneratorSourcePlay>()));
			}

			ASSERT_THAT(AreEqual(0, MutationCount));
			ASSERT_THAT(AreEqual(TransactionCount, TransactionBuffer.GetUndoableTransactionCount()));
			const FSubsonicEventAction_GeneratorSourcePlay* UnchangedAction = Context.FindAction<FSubsonicEventAction_GeneratorSourcePlay>();
			ASSERT_THAT(IsNotNull(UnchangedAction));
			ASSERT_THAT(AreEqual(OriginalName, UnchangedAction->GetAudioHandleName(PlayHandlePath)));
		}
	};
} // namespace UE::Subsonic::Editor::Test
