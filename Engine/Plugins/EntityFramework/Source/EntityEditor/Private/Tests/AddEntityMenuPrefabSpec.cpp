// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/Ticker.h"
#include "Entity.h"
#include "EntityPrefab.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "ObjectTools.h"
#include "SceneGraphEditorUIUtil.h"
#include "SceneGraphUtil.h"
#include "ToolMenu.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::EntityEditor::AddEntityMenuPrefabSpec
{
	// In-memory prefabs only; they are force deleted after each test and never saved.
	const FString PrefabFolder = TEXT("/Game/AddEntityMenuPrefabSpec/");

	// The entity class list is refreshed on a tick after a prefab is created, so the menu is rebuilt each tick until every prefab is listed.
	constexpr int32 MaxTicksToListPrefabs = 200;

	/** Returns the entry of the menu for the class named ClassName, or nullptr if the menu doesn't list it. */
	const FToolMenuEntry* FindEntry(const UToolMenu* Menu, const FString& ClassName)
	{
		for (const FToolMenuSection& Section : Menu->Sections)
		{
			for (const FToolMenuEntry& Entry : Section.Blocks)
			{
				// Entries are named after the full class name, which ends with the class name.
				const FString EntryName = Entry.Name.ToString();
				if (EntryName.EndsWith(ClassName) || EntryName.EndsWith(ClassName + TEXT("_C")))
				{
					return &Entry;
				}
			}
		}
		return nullptr;
	}

	/** Whether the entry is disabled because adding an instance of its class would create a circular dependency. */
	bool IsDisabledAsCircular(const FToolMenuEntry& Entry)
	{
		const FText ExpectedToolTip = FText::Format(NSLOCTEXT("SceneGraphEditorUIUtil", "Add_EntityTooltipDisabled", "An instance of {0} can't be added as it would create a circular dependency."), Entry.Label.Get());
		return Entry.ToolTip.Get().EqualTo(ExpectedToolTip);
	}
}

BEGIN_DEFINE_SPEC(FAddEntityMenuPrefabSpec, "SceneGraph.EditorUI.AddEntityMenu.Prefabs", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	// Raw pointers, not seen by the garbage collector: a new prefab asset is created RF_Standalone, which keeps it alive
	// until AfterEach force deletes it and clears these pointers.
	TArray<UObject*> Assets;
	UEntityPrefab* BasePrefab = nullptr;
	UEntityPrefab* DerivedPrefab = nullptr;
	UEntityPrefab* FurtherDerivedPrefab = nullptr;
	UEntityPrefab* UnrelatedPrefab = nullptr;

	UEntityPrefab* CreatePrefab(const TSubclassOf<verse::entity> BaseType, const FString& BaseName)
	{
		const FString Name = BaseName + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		FText Error;
		UEntityPrefab* Prefab = UE::SceneGraphUtil::CreatePrefabOfType(BaseType, Name, UE::EntityEditor::AddEntityMenuPrefabSpec::PrefabFolder + Name, &Error);
		if (!TestNotNull(FString::Printf(TEXT("Prefab %s is created (%s)"), *Name, *Error.ToString()), Prefab)
			|| !TestNotNull(FString::Printf(TEXT("Prefab %s has a generated class"), *Name), Prefab->GeneratedClass.Get()))
		{
			return nullptr;
		}
		Assets.Add(Prefab);
		return Prefab;
	}
END_DEFINE_SPEC(FAddEntityMenuPrefabSpec)

void FAddEntityMenuPrefabSpec::Define()
{
	using namespace UE::EntityEditor::AddEntityMenuPrefabSpec;

	BeforeEach([this]()
	{
		BasePrefab = CreatePrefab(verse::entity::StaticClass(), TEXT("AddEntityMenuBase"));
		DerivedPrefab = BasePrefab ? CreatePrefab(TSubclassOf<verse::entity>(BasePrefab->GeneratedClass.Get()), TEXT("AddEntityMenuDerived")) : nullptr;
		FurtherDerivedPrefab = DerivedPrefab ? CreatePrefab(TSubclassOf<verse::entity>(DerivedPrefab->GeneratedClass.Get()), TEXT("AddEntityMenuFurtherDerived")) : nullptr;
		UnrelatedPrefab = CreatePrefab(verse::entity::StaticClass(), TEXT("AddEntityMenuUnrelated"));
	});

	AfterEach([this]()
	{
		ObjectTools::ForceDeleteObjects(Assets, false);
		Assets.Empty();
		BasePrefab = nullptr;
		DerivedPrefab = nullptr;
		FurtherDerivedPrefab = nullptr;
		UnrelatedPrefab = nullptr;
	});

	// The prefab editor edits the prefab's default object, and its Add Entity menu is filled for that root entity.
	LatentIt(TEXT("disables prefabs derived from the edited prefab"), EAsyncExecution::ThreadPool, FTimespan::FromSeconds(60), [this](const FDoneDelegate& Done)
	{
		TSharedRef<int32> Ticks = MakeShared<int32>(0);
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this, Done, Ticks](float) -> bool
		{
			if (!BasePrefab || !DerivedPrefab || !FurtherDerivedPrefab || !UnrelatedPrefab)
			{
				Done.Execute();
				return false;
			}

			verse::entity* BaseRoot = CastChecked<verse::entity>(BasePrefab->GeneratedClass->GetDefaultObject());
			UToolMenu* Menu = NewObject<UToolMenu>(GetTransientPackage());
			UE::SceneGraphEditorUIUtil::FillAddEntityMenu(Menu, BaseRoot);

			const FToolMenuEntry* BaseEntry = FindEntry(Menu, BasePrefab->GeneratedClass->GetName());
			const FToolMenuEntry* DerivedEntry = FindEntry(Menu, DerivedPrefab->GeneratedClass->GetName());
			const FToolMenuEntry* FurtherDerivedEntry = FindEntry(Menu, FurtherDerivedPrefab->GeneratedClass->GetName());
			const FToolMenuEntry* UnrelatedEntry = FindEntry(Menu, UnrelatedPrefab->GeneratedClass->GetName());
			const bool bAllListed = BaseEntry && DerivedEntry && FurtherDerivedEntry && UnrelatedEntry;
			if (!bAllListed && ++(*Ticks) < MaxTicksToListPrefabs)
			{
				return true;
			}

			if (TestTrue(TEXT("The Add Entity menu lists every test prefab"), bAllListed) && BaseEntry && DerivedEntry && FurtherDerivedEntry && UnrelatedEntry)
			{
				TestTrue(TEXT("The edited prefab is disabled in its own Add Entity menu"), IsDisabledAsCircular(*BaseEntry));
				TestTrue(TEXT("A prefab derived from the edited prefab is disabled"), IsDisabledAsCircular(*DerivedEntry));
				TestTrue(TEXT("A prefab derived from a prefab derived from the edited prefab is disabled"), IsDisabledAsCircular(*FurtherDerivedEntry));
				TestFalse(TEXT("An unrelated prefab is not disabled"), IsDisabledAsCircular(*UnrelatedEntry));
			}
			Done.Execute();
			return false;
		}));
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
