// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CQTest.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "SSubsonicSelectActionMenu.h"
#include "StandardActions/SubsonicAction_ControlBusMix.h"
#include "StandardActions/SubsonicAction_GeneratorSource.h"
#include "SubsonicEditorSubsystem.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"


namespace UE::Subsonic::Editor::Test
{
	namespace SelectActionMenuTestPrivate
	{
		const FString SoundCategory = TEXT("Sound");
		const FString EventCategory = TEXT("Event");
		const FString GeneratorSourceCategory = TEXT("Generator Source");
		const FString ModulationCategory = TEXT("Modulation");

		// Most standard actions are private to SubsonicEngine, so they are found by path.
		const UScriptStruct* FindEngineAction(const TCHAR* StructName)
		{
			return FindObject<UScriptStruct>(nullptr, *FString::Printf(TEXT("/Script/SubsonicEngine.%s"), StructName));
		}
	} // namespace SelectActionMenuTestPrivate

	TEST_CLASS_WITH_FLAGS(SelectActionMenuTest, "Audio.Subsonic.Editor",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	{
		TEST_METHOD(CategoryFallsBackToTheNearestParent)
		{
			using namespace SelectActionMenuTestPrivate;

			// The one-modifier shells name no Category of their own; their abstract base names it.
			const UScriptStruct* SetSound = FindEngineAction(TEXT("SubsonicEventAction_ActiveSoundSetSound"));
			ASSERT_THAT(IsNotNull(SetSound));
			ASSERT_THAT(IsFalse(SetSound->HasMetaData(TEXT("Category"))));
			ASSERT_THAT(AreEqual(SelectActionMenu::GetCategory(*SetSound), SoundCategory));

			ASSERT_THAT(AreEqual(SelectActionMenu::GetCategory(*FSubsonicEventAction_GeneratorSourcePlay::StaticStruct()), GeneratorSourceCategory));
			ASSERT_THAT(AreEqual(SelectActionMenu::GetCategory(*FSubsonicEventAction_ControlBusMixActivate::StaticStruct()), ModulationCategory));
			ASSERT_THAT(AreEqual(SelectActionMenu::GetCategory(*FSubsonicEventAction_ControlBusMixDeactivate::StaticStruct()), ModulationCategory));

			const UScriptStruct* PlayTemplate = FindEngineAction(TEXT("SubsonicEventAction_MetaSoundTemplatePlay"));
			ASSERT_THAT(IsNotNull(PlayTemplate));
			ASSERT_THAT(AreEqual(SelectActionMenu::GetCategory(*PlayTemplate), SoundCategory));

		}

		TEST_METHOD(DelayEventActionsAreListedUnderEvent)
		{
			using namespace SelectActionMenuTestPrivate;

			for (const TCHAR* StructName : { TEXT("SubsonicEventAction_DelayEvent"), TEXT("SubsonicEventAction_DelayEvent_Cancel") })
			{
				const UScriptStruct* Action = FindEngineAction(StructName);
				ASSERT_THAT(IsNotNull(Action));
				ASSERT_THAT(IsTrue(SelectActionMenu::IsListed(*Action)));
				ASSERT_THAT(AreEqual(SelectActionMenu::GetCategory(*Action), EventCategory));
			}
		}

		TEST_METHOD(HiddenAndAbstractActionsAreNotListed)
		{
			using namespace SelectActionMenuTestPrivate;

			// No standard action is Hidden without being Abstract, so the engine tests' recording action stands in for one.
			const UScriptStruct* HiddenAction = FindObject<UScriptStruct>(nullptr, TEXT("/Script/SubsonicEngineTest.SubsonicExecutorHostTestAction"));
			ASSERT_THAT(IsNotNull(HiddenAction));
			ASSERT_THAT(IsFalse(HiddenAction->HasMetaData(TEXT("Abstract"))));
			ASSERT_THAT(IsFalse(SelectActionMenu::IsListed(*HiddenAction)));

			const UScriptStruct* ModifierActionBase = FindEngineAction(TEXT("SubsonicEventAction_ActiveSoundModifierActionBase"));
			ASSERT_THAT(IsNotNull(ModifierActionBase));
			ASSERT_THAT(IsFalse(SelectActionMenu::IsListed(*ModifierActionBase)));

			ASSERT_THAT(IsTrue(SelectActionMenu::IsListed(*FSubsonicEventAction_GeneratorSourcePlay::StaticStruct())));
		}

		TEST_METHOD(SoundOffersNoFadeActionsAndHidesItsFadeAndFinishModifiers)
		{
			using namespace SelectActionMenuTestPrivate;

			// Play Sound's Attack fades a sound in and Stop Sound's release fades it out, so no action does either alone.
			ASSERT_THAT(IsNull(FindEngineAction(TEXT("SubsonicEventAction_ActiveSoundFadeIn"))));
			ASSERT_THAT(IsNull(FindEngineAction(TEXT("SubsonicEventAction_ActiveSoundFadeOut"))));

			// The modifiers stay, hidden from Modify Sound's modifier menu, as is Execute On Finished for now.
			for (const TCHAR* StructName : { TEXT("SubsonicEventAction_ActiveSoundModifier_FadeIn"), TEXT("SubsonicEventAction_ActiveSoundModifier_FadeOut"),
				TEXT("SubsonicEventAction_ActiveSoundModifier_ExecuteOnFinished") })
			{
				const UScriptStruct* Modifier = FindEngineAction(StructName);
				ASSERT_THAT(IsNotNull(Modifier));
				ASSERT_THAT(IsTrue(Modifier->HasMetaData(TEXT("Hidden"))));
			}
		}

		TEST_METHOD(EveryListedStandardActionHasAGroup)
		{
			using namespace SelectActionMenuTestPrivate;

			ASSERT_THAT(IsNotNull(GEditor));
			USubsonicEditorSubsystem* EditorSubsystem = GEditor->GetEditorSubsystem<USubsonicEditorSubsystem>();
			ASSERT_THAT(IsNotNull(EditorSubsystem));

			int32 NumListed = 0;
			TArray<FString> Ungrouped;
			EditorSubsystem->ForEachActionStruct([&NumListed, &Ungrouped](const UScriptStruct& ActionStruct)
			{
				if (!SelectActionMenu::IsListed(ActionStruct) || ActionStruct.GetPackage()->GetName() != TEXT("/Script/SubsonicEngine"))
				{
					return;
				}

				++NumListed;
				const FString Category = SelectActionMenu::GetCategory(ActionStruct);
				if (Category != SoundCategory && Category != EventCategory && Category != GeneratorSourceCategory && Category != ModulationCategory)
				{
					Ungrouped.Add(ActionStruct.GetName());
				}
			});

			ASSERT_THAT(IsTrue(NumListed > 0));
			ASSERT_THAT(IsTrue(Ungrouped.IsEmpty(), FString::Join(Ungrouped, TEXT(", "))));
		}
	};
} // namespace UE::Subsonic::Editor::Test
