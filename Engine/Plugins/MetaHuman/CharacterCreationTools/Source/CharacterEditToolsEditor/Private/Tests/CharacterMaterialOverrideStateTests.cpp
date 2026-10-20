// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Tools/PreviewMaterial/CharacterPreviewMaterialConfig.h"
#include "Tools/PreviewMaterial/CharacterPreviewMaterialTool.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterPreviewMaterialOverrideHostStateTest,
	"CharacterCreationTools.PreviewMaterial.OverrideHostState",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterPreviewMaterialOverrideHostStateTest::RunTest(const FString& Parameters)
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

	TStrongObjectPtr<UCharacterPreviewMaterialsConfig> AppearanceCatalog(NewObject<UCharacterPreviewMaterialsConfig>());
	AppearanceCatalog->DefaultAppearance = TEXT("Normal");
	UCharacterPreviewMaterialConfig* Normal = NewObject<UCharacterPreviewMaterialConfig>(AppearanceCatalog.Get());
	Normal->DisplayName = FText::FromString(TEXT("Normal"));
	AppearanceCatalog->Configs.Add(TEXT("Normal"), Normal);
	UCharacterPreviewMaterialConfig* Alternate = NewObject<UCharacterPreviewMaterialConfig>(AppearanceCatalog.Get());
	Alternate->DisplayName = FText::FromString(TEXT("Alternate"));
	AppearanceCatalog->Configs.Add(TEXT("Alternate"), Alternate);

	TStrongObjectPtr<UCharacterPreviewMaterialTool> Tool(NewObject<UCharacterPreviewMaterialTool>());
	Tool->SetFlags(RF_Transactional);
	UCharacterPreviewMaterialTool::FInitParams Init{ .ConfigSet = AppearanceCatalog.Get() };
	Tool->Initialize(Init);

	TestTrue(TEXT("Override state defaults empty"), Tool->GetMaterialOverrideState().Overrides.IsEmpty());
	Tool->SetActiveAppearance(TEXT("Alternate"));

	int32 ChangedCount = 0;
	int32 AppearanceCommitCount = 0;
	int32 OverrideCommitCount = 0;
	Tool->OnChanged.AddLambda([&ChangedCount]()
	{
		++ChangedCount;
	});
	Tool->OnCommitted.AddLambda([&AppearanceCommitCount]()
	{
		++AppearanceCommitCount;
	});
	FCharacterMaterialOverrideState PersistedOverrides;
	Tool->OnMaterialOverridesCommitted.AddLambda([&OverrideCommitCount, &PersistedOverrides, &Tool]()
	{
		++OverrideCommitCount;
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
	TestEqual(TEXT("Preview does not commit"), OverrideCommitCount, 0);
	TestEqual(TEXT("Preview does not signal appearance persistence"), AppearanceCommitCount, 0);

	Tool->CommitMaterialOverrides();
	TestEqual(TEXT("Commit publishes the override state"), OverrideCommitCount, 1);
	TestEqual(TEXT("Override commit does not signal appearance persistence"), AppearanceCommitCount, 0);
	const int32 ChangesAfterCommit = ChangedCount;
	Tool->CommitMaterialOverrides();
	TestEqual(TEXT("Unchanged commit is a no-op"), OverrideCommitCount, 1);
	TestEqual(TEXT("Unchanged commit does not repaint"), ChangedCount, ChangesAfterCommit);

	FCharacterMaterialOverrideState EmptyPreview;
	Tool->PreviewMaterialOverrides(EmptyPreview);
	TestEqual(TEXT("Live preview leaves persisted overrides unchanged"), PersistedOverrides.Overrides.Num(), 1);
	TestTrue(TEXT("Undo committed overrides"), GEditor->UndoTransaction());
	TestTrue(TEXT("Undo updates persistence even when the preview already matches"), PersistedOverrides.Overrides.IsEmpty());
	TestTrue(TEXT("Undo restores empty working state"), Tool->GetMaterialOverrideState().Overrides.IsEmpty());
	TestEqual(TEXT("Undo notifies override persistence"), OverrideCommitCount, 2);
	TestEqual(TEXT("Undo uses base undo mirroring"), AppearanceCommitCount, 1);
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
	TestEqual(TEXT("Redo notifies override persistence"), OverrideCommitCount, 3);
	TestEqual(TEXT("Redo uses base undo mirroring"), AppearanceCommitCount, 2);

	FCharacterPreviewMaterialState RestoredAppearance;
	RestoredAppearance.ActiveAppearanceName = TEXT("Normal");
	Tool->SetState(RestoredAppearance);
	TestEqual(TEXT("Appearance restore leaves override state independent"), Tool->GetMaterialOverrideState().Overrides.Num(), 1);
	FCharacterMaterialOverrideState EmptyState;
	Tool->SetMaterialOverrideState(EmptyState);
	TestTrue(TEXT("Restore replaces committed and working override state"), Tool->GetMaterialOverrideState().Overrides.IsEmpty());
	TestEqual(TEXT("Restore does not request persistence"), OverrideCommitCount, 3);
	TestEqual(TEXT("Restore does not signal appearance persistence"), AppearanceCommitCount, 2);

	Tool->PreviewMaterialOverrides(EditedState);
	Tool->CommitMaterialOverrides();
	const int32 CommitsBeforeDisable = OverrideCommitCount;
	EditedOverride.bEnabled = false;
	Tool->PreviewMaterialOverrides(EditedState);
	TestTrue(TEXT("Preview does not persist the enabled flag"), PersistedOverrides.Overrides[0].bEnabled);
	Tool->CommitMaterialOverrides();
	TestEqual(TEXT("Changing only Enabled commits"), OverrideCommitCount, CommitsBeforeDisable + 1);
	TestFalse(TEXT("Disabled overrides remain persisted"), PersistedOverrides.Overrides[0].bEnabled);
	TestTrue(TEXT("Disabling preserves the selected material"), PersistedOverrides.Overrides[0].Material == EditedOverride.Material);
	TestTrue(TEXT("Disabling preserves inheritance"), PersistedOverrides.Overrides[0].bInheritParameters);
	Tool->CommitMaterialOverrides();
	TestEqual(TEXT("Committing the same disabled state is a no-op"), OverrideCommitCount, CommitsBeforeDisable + 1);
	TestTrue(TEXT("Undo disabling the override"), GEditor->UndoTransaction());
	TestTrue(TEXT("Undo restores Enabled in persistence"), PersistedOverrides.Overrides[0].bEnabled);
	TestTrue(TEXT("Redo disabling the override"), GEditor->RedoTransaction());
	TestFalse(TEXT("Redo restores disabled state in persistence"), PersistedOverrides.Overrides[0].bEnabled);
	Tool->SetMaterialOverrideState(PersistedOverrides);
	TestFalse(TEXT("Restoring saved state retains disabled overrides"), Tool->GetMaterialOverrideState().Overrides[0].bEnabled);

	Tool->OnChanged.Clear();
	Tool->OnCommitted.Clear();
	Tool->OnMaterialOverridesCommitted.Clear();
	Tool->Shutdown();
	return true;
}

#endif
