// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Framework/Application/SlateApplication.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/PropertyBag.h"
#include "Tools/CharacterEditAssetLock.h"
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"
#include "Tools/MaterialEditing/CharacterMaterialEditTool.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

namespace
{
class FScopedPreviewMaterialTransactionBuffer
{
public:
	FScopedPreviewMaterialTransactionBuffer()
	{
		if (GEditor == nullptr || GEditor->Trans.Get() == nullptr || GEditor->Trans->IsActive() || GIsTransacting)
		{
			return;
		}

		// Undoing flushes a focused text edit into the transaction buffer first, which could consume the undo meant for the test.
		if (FSlateApplication::IsInitialized())
		{
			FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::SetDirectly);
		}

		OriginalBuffer.Reset(GEditor->Trans.Get());
		TestBuffer.Reset(NewObject<UTransBuffer>(GetTransientPackage()));
		if (!TestBuffer.IsValid())
		{
			OriginalBuffer.Reset();
			return;
		}

		TestBuffer->SetFlags(RF_Transient);
		TestBuffer->Initialize(1024 * 1024);
		GEditor->Trans = TestBuffer.Get();
		bInstalled = true;
	}

	~FScopedPreviewMaterialTransactionBuffer()
	{
		if (bInstalled && GEditor != nullptr)
		{
			GEditor->Trans = OriginalBuffer.Get();
		}
	}

	bool IsValid() const
	{
		return bInstalled;
	}

private:
	TStrongObjectPtr<UTransactor> OriginalBuffer;
	TStrongObjectPtr<UTransBuffer> TestBuffer;
	bool bInstalled = false;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterMaterialEditOverrideHostStateTest,
	"CharacterCreationTools.MaterialEdit.OverrideHostState",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterMaterialEditOverrideHostStateTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("Editor transaction host available"), GEditor))
	{
		return false;
	}
	FScopedPreviewMaterialTransactionBuffer TransactionBuffer;
	if (!TestTrue(TEXT("Isolated transaction buffer available"), TransactionBuffer.IsValid()))
	{
		return false;
	}

	TStrongObjectPtr<UCharacterMaterialEditConfigSet> ConfigSet(NewObject<UCharacterMaterialEditConfigSet>());
	ConfigSet->DefaultAppearance = TEXT("Normal");
	UCharacterMaterialAppearance* Normal = NewObject<UCharacterMaterialAppearance>(ConfigSet.Get());
	Normal->DisplayName = FText::FromString(TEXT("Normal"));
	ConfigSet->Appearances.Add(TEXT("Normal"), Normal);
	UCharacterMaterialAppearance* Alternate = NewObject<UCharacterMaterialAppearance>(ConfigSet.Get());
	Alternate->DisplayName = FText::FromString(TEXT("Alternate"));
	ConfigSet->Appearances.Add(TEXT("Alternate"), Alternate);

	TStrongObjectPtr<UCharacterMaterialEditTool> Tool(NewObject<UCharacterMaterialEditTool>());
	Tool->SetFlags(RF_Transactional);
	UCharacterMaterialEditTool::FInitParams InitParams;
	InitParams.ConfigSet = ConfigSet.Get();
	Tool->Initialize(InitParams);
	const TSharedRef<FCharacterEditAssetLock> AssetLock = MakeShared<FCharacterEditAssetLock>(ConfigSet.Get());
	Tool->SetAssetLock(AssetLock);

	TestTrue(TEXT("Override state defaults empty"), Tool->GetMaterialOverrideState().Overrides.IsEmpty());
	Tool->SetActiveAppearance(TEXT("Alternate"));

	int32 ChangedCount = 0;
	int32 CommitCount = 0;
	Tool->OnChanged.AddLambda([&ChangedCount](FConstStructView)
	{
		++ChangedCount;
	});
	FCharacterMaterialOverrideState PersistedOverrides;
	Tool->OnCommitted.AddLambda([&CommitCount, &PersistedOverrides, &Tool](FConstStructView)
	{
		++CommitCount;
		PersistedOverrides = Tool->GetMaterialOverrideState();
	});

	FCharacterMaterialOverrideState EditedState;
	FCharacterMaterialOverride& EditedOverride = EditedState.Overrides.AddDefaulted_GetRef();
	TestTrue(TEXT("Overrides are enabled by default"), EditedOverride.bEnabled);
	EditedOverride.Slot.MeshName = TEXT("Face");
	EditedOverride.Slot.MaterialSlotName = TEXT("Skin");
	EditedOverride.Material = UMaterial::GetDefaultMaterial(MD_Surface);
	EditedOverride.bInheritParameters = true;
	Tool->PreviewMaterialOverrides(EditedState);
	TestEqual(TEXT("Preview updates the working state"), Tool->GetMaterialOverrideState().Overrides.Num(), 1);
	TestEqual(TEXT("Preview does not commit"), CommitCount, 0);

	Tool->CommitMaterialOverrides();
	TestEqual(TEXT("Commit publishes the override state"), CommitCount, 1);
	const int32 ChangesAfterCommit = ChangedCount;
	Tool->CommitMaterialOverrides();
	TestEqual(TEXT("Unchanged commit is a no-op"), CommitCount, 1);
	TestEqual(TEXT("Unchanged commit does not repaint"), ChangedCount, ChangesAfterCommit);

	FCharacterMaterialOverrideState EmptyPreview;
	Tool->PreviewMaterialOverrides(EmptyPreview);
	TestEqual(TEXT("Live preview leaves persisted overrides unchanged"), PersistedOverrides.Overrides.Num(), 1);
	TestTrue(TEXT("Undo committed overrides"), GEditor->UndoTransaction());
	TestTrue(TEXT("Undo updates persistence even when the preview already matches"), PersistedOverrides.Overrides.IsEmpty());
	TestTrue(TEXT("Undo restores empty working state"), Tool->GetMaterialOverrideState().Overrides.IsEmpty());
	TestEqual(TEXT("Undo notifies persistence once"), CommitCount, 2);
	TestEqual(TEXT("Undo preserves the independent appearance selection"), Tool->GetActiveAppearance(), FName(TEXT("Alternate")));
	Tool->PreviewMaterialOverrides(EditedState);
	TestTrue(TEXT("Redo committed overrides"), GEditor->RedoTransaction());
	TestEqual(TEXT("Redo updates persistence even when the preview already matches"), PersistedOverrides.Overrides.Num(), 1);
	TestEqual(TEXT("Redo restores override working state"), Tool->GetMaterialOverrideState().Overrides.Num(), 1);
	if (Tool->GetMaterialOverrideState().Overrides.Num() == 1)
	{
		TestTrue(TEXT("Redo restores the assigned material"), Tool->GetMaterialOverrideState().Overrides[0].Material.Get() == UMaterial::GetDefaultMaterial(MD_Surface));
		TestTrue(TEXT("Redo restores parameter inheritance"), Tool->GetMaterialOverrideState().Overrides[0].bInheritParameters);
	}
	TestEqual(TEXT("Redo notifies persistence once"), CommitCount, 3);

	FCharacterPreviewMaterialState RestoredAppearance;
	RestoredAppearance.ActiveAppearanceName = TEXT("Normal");
	Tool->SetAppearanceState(RestoredAppearance);
	TestEqual(TEXT("Appearance restore leaves override state independent"), Tool->GetMaterialOverrideState().Overrides.Num(), 1);
	FCharacterMaterialOverrideState EmptyState;
	Tool->SetMaterialOverrideState(EmptyState);
	TestTrue(TEXT("Restore replaces committed and working override state"), Tool->GetMaterialOverrideState().Overrides.IsEmpty());
	TestEqual(TEXT("Restore does not request persistence"), CommitCount, 3);

	Tool->PreviewMaterialOverrides(EditedState);
	Tool->CommitMaterialOverrides();
	const int32 CommitsBeforeDisable = CommitCount;
	const bool bIsOverridePersisted = TestEqual(TEXT("Committing an override persists it"), PersistedOverrides.Overrides.Num(), 1);
	if (!bIsOverridePersisted)
	{
		Tool->OnChanged.Clear();
		Tool->OnCommitted.Clear();
		Tool->Shutdown();
		return true;
	}
	EditedOverride.bEnabled = false;
	Tool->PreviewMaterialOverrides(EditedState);
	TestTrue(TEXT("Preview does not persist the enabled flag"), PersistedOverrides.Overrides[0].bEnabled);
	Tool->CommitMaterialOverrides();
	TestEqual(TEXT("Changing only Enabled commits"), CommitCount, CommitsBeforeDisable + 1);
	const bool bIsDisabledPersisted = TestEqual(TEXT("Disabling keeps the override persisted"), PersistedOverrides.Overrides.Num(), 1);
	if (bIsDisabledPersisted)
	{
		TestFalse(TEXT("Disabled overrides remain persisted"), PersistedOverrides.Overrides[0].bEnabled);
		TestTrue(TEXT("Disabling preserves the selected material"), PersistedOverrides.Overrides[0].Material == EditedOverride.Material);
		TestTrue(TEXT("Disabling preserves inheritance"), PersistedOverrides.Overrides[0].bInheritParameters);
	}
	Tool->CommitMaterialOverrides();
	TestEqual(TEXT("Committing the same disabled state is a no-op"), CommitCount, CommitsBeforeDisable + 1);
	TestTrue(TEXT("Undo disabling the override"), GEditor->UndoTransaction());
	TestTrue(TEXT("Undo restores Enabled in persistence"), PersistedOverrides.Overrides.Num() == 1 && PersistedOverrides.Overrides[0].bEnabled);
	TestTrue(TEXT("Redo disabling the override"), GEditor->RedoTransaction());
	TestTrue(TEXT("Redo restores disabled state in persistence"), PersistedOverrides.Overrides.Num() == 1 && !PersistedOverrides.Overrides[0].bEnabled);
	Tool->SetMaterialOverrideState(PersistedOverrides);
	TestTrue(TEXT("Restoring saved state retains disabled overrides"),
		Tool->GetMaterialOverrideState().Overrides.Num() == 1 && !Tool->GetMaterialOverrideState().Overrides[0].bEnabled);

	Tool->OnChanged.Clear();
	Tool->OnCommitted.Clear();
	Tool->Shutdown();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterMaterialEditParameterUndoTest,
	"CharacterCreationTools.MaterialEdit.ParameterUndo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterMaterialEditParameterUndoTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("Editor transaction host available"), GEditor))
	{
		return false;
	}
	FScopedPreviewMaterialTransactionBuffer TransactionBuffer;
	if (!TestTrue(TEXT("Isolated transaction buffer available"), TransactionBuffer.IsValid()))
	{
		return false;
	}

	TStrongObjectPtr<UCharacterMaterialEditConfigSet> ConfigSet(NewObject<UCharacterMaterialEditConfigSet>());
	UCharacterMaterialEditConfig* SkinConfig = NewObject<UCharacterMaterialEditConfig>(ConfigSet.Get());
	SkinConfig->CustomPropertiesStruct.AddProperty(TEXT("Gloss"), EPropertyBagPropertyType::Float);
	ConfigSet->Configs.Add(TEXT("Skin"), SkinConfig);

	FInstancedStruct InitialState;
	InitialState.InitializeAs(SkinConfig->CustomPropertiesStruct.GetPropertyBagStruct(), SkinConfig->CustomPropertiesStruct.GetValue().GetMemory());

	TStrongObjectPtr<UCharacterMaterialEditTool> Tool(NewObject<UCharacterMaterialEditTool>());
	Tool->SetFlags(RF_Transactional);
	UCharacterMaterialEditTool::FInitParams InitParams;
	InitParams.ConfigSet = ConfigSet.Get();
	InitParams.InitialParameterStates.Add(TEXT("Skin"), InitialState);
	Tool->Initialize(InitParams);

	auto IsGlossNearly = [&Tool](float InExpected)
	{
		const FInstancedStruct State = Tool->GetState(TEXT("Skin"));
		const FFloatProperty* GlossProperty = CastField<FFloatProperty>(State.GetScriptStruct()->FindPropertyByName(TEXT("Gloss")));
		return GlossProperty && FMath::IsNearlyEqual(GlossProperty->GetPropertyValue_InContainer(State.GetMemory()), InExpected);
	};

	auto PreviewGloss = [&Tool](float InValue)
	{
		FInstancedStruct State = Tool->GetState(TEXT("Skin"));
		const FFloatProperty* GlossProperty = CastFieldChecked<FFloatProperty>(State.GetScriptStruct()->FindPropertyByName(TEXT("Gloss")));
		GlossProperty->SetPropertyValue_InContainer(State.GetMutableMemory(), InValue);
		Tool->PreviewState(TEXT("Skin"), State);
	};

	int32 CommitCount = 0;
	bool bPersistedGlossCommitted = false;
	Tool->OnCommitted.AddLambda([&CommitCount, &bPersistedGlossCommitted, &IsGlossNearly](FConstStructView)
	{
		++CommitCount;
		bPersistedGlossCommitted = IsGlossNearly(0.25f);
	});

	PreviewGloss(0.25f);
	TestTrue(TEXT("Parameter preview applies"), IsGlossNearly(0.25f));
	Tool->Commit(TEXT("Skin"));
	TestEqual(TEXT("Parameter commit notifies persistence once"), CommitCount, 1);
	TestTrue(TEXT("Persistence sees the committed parameter"), bPersistedGlossCommitted);

	TestTrue(TEXT("Undo committed parameter"), GEditor->UndoTransaction());
	TestEqual(TEXT("Parameter undo notifies persistence once"), CommitCount, 2);
	TestFalse(TEXT("Persistence sees the restored parameter on undo"), bPersistedGlossCommitted);
	TestTrue(TEXT("Undo restores the previous parameter value"), IsGlossNearly(0.0f));

	TestTrue(TEXT("Redo committed parameter"), GEditor->RedoTransaction());
	TestEqual(TEXT("Parameter redo notifies persistence once"), CommitCount, 3);
	TestTrue(TEXT("Redo restores the committed parameter value"), IsGlossNearly(0.25f));

	// An override transaction does not restore the parameter state, so the uncommitted parameter preview survives its undo.
	FCharacterMaterialOverrideState EditedState;
	FCharacterMaterialOverride& EditedOverride = EditedState.Overrides.AddDefaulted_GetRef();
	EditedOverride.Slot.MeshName = TEXT("Face");
	EditedOverride.Slot.MaterialSlotName = TEXT("Skin");
	EditedOverride.Material = UMaterial::GetDefaultMaterial(MD_Surface);
	Tool->PreviewMaterialOverrides(EditedState);
	Tool->CommitMaterialOverrides();
	PreviewGloss(0.75f);
	TestTrue(TEXT("Parameter preview applies after an override commit"), IsGlossNearly(0.75f));
	TestTrue(TEXT("Undo committed overrides"), GEditor->UndoTransaction());
	TestTrue(TEXT("Override undo restores the override state"), Tool->GetMaterialOverrideState().Overrides.IsEmpty());
	TestTrue(TEXT("Override undo keeps the parameter preview"), IsGlossNearly(0.75f));

	Tool->OnCommitted.Clear();
	Tool->Shutdown();
	return true;
}

#endif
