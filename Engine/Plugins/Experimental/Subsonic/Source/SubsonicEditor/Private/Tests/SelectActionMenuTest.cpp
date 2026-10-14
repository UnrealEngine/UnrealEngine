// Copyright Epic Games, Inc. All Rights Reserved.

#include "CQTest.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "SSubsonicSelectActionMenu.h"
#include "StandardActions/SubsonicAction_GeneratorSource.h"
#include "SubsonicEditorSubsystem.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"


namespace UE::Subsonic::Editor::Test
{
	namespace SelectActionMenuTestPrivate
	{
		const FString AudioComponentCategory = TEXT("Audio Component (Legacy)");
		const FString GeneratorSourceCategory = TEXT("Generator Source");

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
			const UScriptStruct* SetSound = FindEngineAction(TEXT("SubsonicEventAction_AudioComponentSetSound"));
			ASSERT_THAT(IsNotNull(SetSound));
			ASSERT_THAT(IsFalse(SetSound->HasMetaData(TEXT("Category"))));
			ASSERT_THAT(AreEqual(SelectActionMenu::GetCategory(*SetSound), AudioComponentCategory));

			ASSERT_THAT(AreEqual(SelectActionMenu::GetCategory(*FSubsonicEventAction_GeneratorSourcePlay::StaticStruct()), GeneratorSourceCategory));

			const UScriptStruct* PlayTemplate = FindEngineAction(TEXT("SubsonicEventAction_MetaSoundTemplatePlay"));
			ASSERT_THAT(IsNotNull(PlayTemplate));
			ASSERT_THAT(AreEqual(SelectActionMenu::GetCategory(*PlayTemplate), AudioComponentCategory));
		}

		TEST_METHOD(HiddenAndAbstractActionsAreNotListed)
		{
			using namespace SelectActionMenuTestPrivate;

			const UScriptStruct* DelayEvent = FindEngineAction(TEXT("SubsonicEventAction_DelayEvent"));
			ASSERT_THAT(IsNotNull(DelayEvent));
			ASSERT_THAT(IsFalse(SelectActionMenu::IsListed(*DelayEvent)));

			const UScriptStruct* ModifierActionBase = FindEngineAction(TEXT("SubsonicEventAction_AudioComponentModifierActionBase"));
			ASSERT_THAT(IsNotNull(ModifierActionBase));
			ASSERT_THAT(IsFalse(SelectActionMenu::IsListed(*ModifierActionBase)));

			ASSERT_THAT(IsTrue(SelectActionMenu::IsListed(*FSubsonicEventAction_GeneratorSourcePlay::StaticStruct())));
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
				if (Category != AudioComponentCategory && Category != GeneratorSourceCategory)
				{
					Ungrouped.Add(ActionStruct.GetName());
				}
			});

			ASSERT_THAT(IsTrue(NumListed > 0));
			ASSERT_THAT(IsTrue(Ungrouped.IsEmpty(), FString::Join(Ungrouped, TEXT(", "))));
		}
	};
} // namespace UE::Subsonic::Editor::Test
