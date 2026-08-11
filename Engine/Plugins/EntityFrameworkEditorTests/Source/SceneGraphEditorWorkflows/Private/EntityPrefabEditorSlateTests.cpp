// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/Build.h"

#if WITH_AUTOMATION_WORKER

/**
 * Slate-layer tests for the Entity Prefab Editor.
 *
 * PHILOSOPHY
 * ----------
 * These tests exercise the actual Slate widget code inside FEntityPrefabToolkit
 * WITHOUT simulating any input events.  The approach:
 *
 *   1. Create a clean isolated editor world via FEntityTestContext.
 *   2. Build a small entity hierarchy, convert it to a prefab asset, and open
 *      it in the prefab editor via UAssetEditorSubsystem — this creates the
 *      full Slate widget hierarchy (viewport, outliner, details panel,
 *      command list bindings, TEDS selection queries, etc.).
 *   3. Drive the toolkit programmatically:
 *        - Selection : FEntityPrefabToolkit::SelectEntity()
 *        - Query     : FEntityPrefabToolkit::QuerySelectedEntities()
 *        - Commands  : GetToolkitCommands()->CanExecuteAction() / TryExecuteAction()
 *
 * This is different from:
 *   • The pure-API tests in EntityPrefabTests.cpp — those never touch the editor
 *     widget layer.
 *   • The old IAutomationDriver tests — those simulated mouse / keyboard input,
 *     which made them fragile (focus / resolution / input-device dependent).
 */

#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "EntityPrefab.h"
#include "EntityPrefabEditor.h"
#include "EntityPrefabToolkit.h"
#include "EntityProxyActor.h"
#include "Entity.h"
#include "EntityTestUtils.h"
#include "PrefabTestComponents.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/GenericCommands.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "ObjectTools.h"
#include "SceneGraphUtil.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "ScopedTransaction.h"
#include "SVerseClassCombo.h"
#include "TickableEditorObject.h"
#include "Types/ISlateMetaData.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"
#include "SSubobjectEditor.h"
#include "Widgets/Views/SListView.h"
#include "SceneGraphEditorUtil.h"

DEFINE_LOG_CATEGORY_STATIC(LogEntityPrefabEditorSlateTests, Log, All);

static TAutoConsoleVariable<int32> CVarFlushUntilMaxAttempts(
	TEXT("EntityPrefabEditorSlateTests.FlushUntilMaxAttempts"),
	100,
	TEXT("Maximum tick attempts in FlushUntil() calls inside EntityPrefabEditorSlateTests. Increase when debugging slow async operations.")
);

static TAutoConsoleVariable<int32> CVarEnableAPIIteration(
	TEXT("EntityPrefabEditorSlateTests.EnableAPIIteration"),
	1,
	TEXT("Set to 0 to skip the API iteration in EntityPrefabEditorSlateTests.")
);

static TAutoConsoleVariable<int32> CVarEnableUIIteration(
	TEXT("EntityPrefabEditorSlateTests.EnableUIIteration"),
	1,
	TEXT("Set to 0 to skip the UI iteration in EntityPrefabEditorSlateTests.")
);

#define LOCTEXT_NAMESPACE "EntityPrefabEditorSlateTests"

#define REQUIRE(expr) if (!(expr)) { \
	AddError(FString::Printf(TEXT("Test aborted - required expression is false: '%s'"), TEXT(#expr))); \
	return; }

namespace FEntityPrefabEditorSlateTests
{

BEGIN_DEFINE_SPEC(FEntityPrefabEditorSlateTestFixture, "SceneGraph.EntityPrefabEditor.Slate", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

	// -------------------------------------------------------------------------
	// Fixture state — set in BeforeEach, cleared in AfterEach
	// -------------------------------------------------------------------------

	TUniquePtr<FEntityTestHelpers::FEntityTestContext> TestContext;
	UWorld*               TestWorld             = nullptr;
	TArray<UObject*>      TempAssets;
	UEntityPrefab*        TestPrefab            = nullptr;
	FEntityPrefabToolkit* Toolkit               = nullptr;
	verse::entity*        PrefabRootArchetype   = nullptr;

	TFunction<verse::component*(verse::entity*, TSubclassOf<verse::component>)> AddComponentFunc;
	TFunction<void(verse::entity*, const verse::component*)>                    RemoveComponentFunc;
	TFunction<void(verse::entity*)>                                             DeleteEntityFunc;
	TFunction<void(verse::entity*)>                                             DuplicateEntityFunc;


	// -------------------------------------------------------------------------
	// Helpers
	// -------------------------------------------------------------------------

	/**
	 * Convenience wrapper around SelectEntity that flushes all deferred TEDS
	 * state before returning.
	 *
	 * The TEDS rows for prefab archetype entities are reserved and mapped during
	 * entity::Initialize(), but their archetypes (and columns such as FEntityTag /
	 * FTypedElementUObjectColumn) are only assigned during the UEditorDataStorage
	 * pre-Mass tick.  Similarly, the FTypedElementSelectionColumn written by
	 * SelectEntity() is queued in DirectDeferredCommands when the row is still
	 * unassigned, and only committed during ProcessCommands() in that same tick.
	 *
	 * FSlateApplication::Tick() does NOT drive the Mass tick — only
	 * UEditorEngine::Tick() does (via FMassEditorTickFunction : FTickableEditorObject).
	 * We therefore fire all FTickableEditorObject instances explicitly, which
	 * triggers UMassEntityEditorSubsystem::Tick() →
	 *   OnPreTickDelegate → UEditorDataStorage::OnPreMassTick() →
	 *     TickPendingUObjectRegistration()  (assigns rows / adds FEntityTag etc.)
	 *     ProcessCommands()                 (commits FTypedElementSelectionColumn)
	 * After this point QuerySelectedEntities() will find the selected entity.
	 */
	void SelectAndFlush(const verse::entity* Entity, FEntityPrefabToolkit::ESelectionType Type = FEntityPrefabToolkit::ESelectionType::Replace)
	{
		Toolkit->SelectEntity(Entity, Type);
		// Drive the Mass/TEDS tick to flush deferred row assignments and the
		// queued FTypedElementSelectionColumn addition.
		FTickableEditorObject::TickObjects(0.01f);
		FSlateApplication::Get().Tick();
	}

	/**
	 * Ticks the Mass/TEDS and Slate subsystems until Condition() returns true
	 * or MaxAttempts is exhausted.
	 *
	 * TEDS state changes (selection-column writes, row cleanup, query-cache
	 * invalidation) are deferred across multiple Mass processing cycles.
	 * Rather than hard-coding a fixed tick count that is fragile to timing
	 * changes, use this helper to drive ticks until the expected state
	 * actually arrives, and let the subsequent TestEqual report the failure
	 * if it never does.
	 *
	 * Returns true if the condition was satisfied before MaxAttempts ran out.
	 */
	bool FlushUntil(TFunctionRef<bool()> Condition)
	{
		int32 MaxAttempts = CVarFlushUntilMaxAttempts.GetValueOnGameThread();
		for (int32 i = 0; i < MaxAttempts; ++i)
		{
			if (Condition())
			{
				return true;
			}
			FTickableEditorObject::TickObjects(0.01f);
			FSlateApplication::Get().Tick();
		}
		const bool bConditionMet = Condition();
		if (!bConditionMet)
		{
			UE_LOG(LogEntityPrefabEditorSlateTests, Warning, TEXT("FlushUntil reached max attempts (%d) without condition being met"), MaxAttempts);
		}
		return bConditionMet;
	}

	// Retries the Copy command until the clipboard carries entity data (Paste becomes
	// enabled), working around transient Windows clipboard access denials (error 5).
	// Pre-clears the clipboard first so CanExecuteAction(Paste) is a reliable success
	// indicator rather than returning true from a previous test's stale clipboard data.
	// Returns true if the copy succeeded within the retry window.
	bool ExecuteCopyWithRetry(const TSharedRef<FUICommandList>& Commands)
	{
		FPlatformApplicationMisc::ClipboardCopy(TEXT(""));
		const TSharedRef<const FUICommandInfo> CopyCmd  = FGenericCommands::Get().Copy.ToSharedRef();
		const TSharedRef<const FUICommandInfo> PasteCmd = FGenericCommands::Get().Paste.ToSharedRef();
		const int32 MaxAttempts = CVarFlushUntilMaxAttempts.GetValueOnGameThread();
		for (int32 Attempt = 0; Attempt < MaxAttempts; ++Attempt)
		{
			Commands->TryExecuteAction(CopyCmd);
			if (Commands->CanExecuteAction(PasteCmd))
			{
				return true;
			}
			FTickableEditorObject::TickObjects(0.01f);
			FSlateApplication::Get().Tick();
		}
		return false;
	}

	/**
	 * Takes an already-created root entity, creates the prefab asset, opens it
	 * in the prefab editor, and populates Toolkit / PrefabRootArchetype.
	 *
	 * Called by SetupEditorWithPrefab and SetupEditorWithNestedPrefab so that
	 * the editor-opening boilerplate is not duplicated.
	 *
	 * Returns false (with an error recorded) if any step fails.
	 */
	bool OpenPrefabFromRootEntity(verse::entity* RootEntity)
	{
		check(RootEntity != nullptr);

		const FString PrefabName    = FString("SlateTestPrefab_") + FGuid::NewGuid().ToString(EGuidFormats::Short);
		const FString PrefabPackage = FString("/Game/") + PrefabName;

		TestPrefab = UE::SceneGraphUtil::CreateEmptyPrefab(PrefabName, PrefabPackage);
		if (!TestNotNull(TEXT("TestPrefab"), TestPrefab))
		{
			return false;
		}
		TempAssets.Add(TestPrefab);

		verse::entity* PrefabInstance = UE::SceneGraphUtil::CreatePrefabFromEntity(RootEntity, TestPrefab);
		if (!TestNotNull(TEXT("PrefabInstance"), PrefabInstance))
		{
			return false;
		}

		// Open the prefab in the editor — creates the full Slate widget hierarchy,
		// registers the command list, sets up TEDS selection queries.
		UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();

		if (!TestTrue(TEXT("OpenEditorForAsset"), AssetEditorSubsystem->OpenEditorForAsset(TestPrefab)))
		{
			return false;
		}

		// Wait until the editor, its toolkit, and the root entity are all ready.
		//
		// PostInitAssetEditor is deferred after OpenEditorForAsset, and TEDS entity-row
		// assignment (which populates GetRootEntity) is driven by FTickableEditorObject.
		// Rather than guessing a fixed tick count we poll the fully observable end-state:
		// the UEntityPrefabEditor for this asset exists, has a live toolkit, and that
		// toolkit already knows its root entity.
		//
		// FindEditorForAsset returns IAssetEditorInstance* — a plain C++ interface,
		// not a UINTERFACE — so Cast<> cannot be used.  Find the UEntityPrefabEditor
		// via TObjectIterator, filtered by the specific asset being edited so we
		// cannot accidentally pick up an editor for a different prefab asset.
		// GetObjectsToEdit is protected in UEntityPrefabEditor but public on the
		// UAssetEditor base; calling through UAssetEditor* is valid C++ and still
		// dispatches to the overridden implementation at runtime.
		UEntityPrefabEditor* EditorObject = nullptr;
		FlushUntil([this, &EditorObject]()
		{
			for (TObjectIterator<UEntityPrefabEditor> It; It; ++It)
			{
				TArray<UObject*> EditingObjects;
				static_cast<UAssetEditor*>(*It)->GetObjectsToEdit(EditingObjects);
				if (EditingObjects.Contains(TestPrefab))
				{
					FEntityPrefabToolkit* T = (*It)->GetEntityPrefabToolkit();
					if (T && T->GetRootEntity())
					{
						EditorObject = *It;
						return true;
					}
				}
			}
			return false;
		});

		if (!TestNotNull(TEXT("UEntityPrefabEditor"), EditorObject))
		{
			return false;
		}

		Toolkit = EditorObject->GetEntityPrefabToolkit();
		if (!TestNotNull(TEXT("FEntityPrefabToolkit"), Toolkit))
		{
			return false;
		}

		PrefabRootArchetype = Toolkit->GetRootEntity();
		if (!TestNotNull(TEXT("PrefabRootArchetype"), PrefabRootArchetype))
		{
			return false;
		}

		return true;
	}

	/**
	 * Create a prefab with the given number of child entities under a root,
	 * open it in the prefab editor, and populate Toolkit / PrefabRootArchetype.
	 *
	 * Using FEntityTestContext ensures the source entities live in a clean,
	 * isolated world with no pre-existing state that could affect entity counts
	 * or selection queries.
	 *
	 * Returns false (with an error recorded) if any step fails.
	 */
	bool SetupEditorWithPrefab(int32 NumChildren = 1)
	{
		check(TestWorld != nullptr);
		check(NumChildren >= 0);

		// Create source root entity
		UE::SceneGraphUtil::FCreateEntityParams RootParams(TestWorld);
		RootParams.SetEntityName(FName("PrefabRoot"));
		verse::entity* RootEntity = UE::SceneGraphUtil::CreateEntity(RootParams);
		if (!TestNotNull(TEXT("Source root entity"), RootEntity))
		{
			return false;
		}

		// Create source child entities
		for (int32 i = 0; i < NumChildren; ++i)
		{
			UE::SceneGraphUtil::FCreateEntityParams ChildParams(TestWorld);
			ChildParams.SetEntityName(FName(*FString::Printf(TEXT("PrefabChild%d"), i)));
			ChildParams.SetParentEntity(RootEntity);
			verse::entity* ChildEntity = UE::SceneGraphUtil::CreateEntity(ChildParams);
			if (!TestNotNull(TEXT("Source child entity"), ChildEntity))
			{
				return false;
			}
		}

		return OpenPrefabFromRootEntity(RootEntity);
	}

	/**
	 * Create a prefab with a 3-level hierarchy (root → child → grandchild),
	 * open it in the prefab editor, and populate Toolkit / PrefabRootArchetype.
	 *
	 * Used by tests that need to verify subtree operations (e.g. delete-subtree,
	 * duplicate-preserves-children).
	 *
	 * Returns false (with an error recorded) if any step fails.
	 */
	bool SetupEditorWithNestedPrefab()
	{
		check(TestWorld != nullptr);

		UE::SceneGraphUtil::FCreateEntityParams RootParams(TestWorld);
		RootParams.SetEntityName(FName("PrefabRoot"));
		verse::entity* RootEntity = UE::SceneGraphUtil::CreateEntity(RootParams);
		if (!TestNotNull(TEXT("Source root entity"), RootEntity))
		{
			return false;
		}

		UE::SceneGraphUtil::FCreateEntityParams ChildParams(TestWorld);
		ChildParams.SetEntityName(FName("PrefabChild"));
		ChildParams.SetParentEntity(RootEntity);
		verse::entity* ChildEntity = UE::SceneGraphUtil::CreateEntity(ChildParams);
		if (!TestNotNull(TEXT("Source child entity"), ChildEntity))
		{
			return false;
		}

		UE::SceneGraphUtil::FCreateEntityParams GrandChildParams(TestWorld);
		GrandChildParams.SetEntityName(FName("PrefabGrandChild"));
		GrandChildParams.SetParentEntity(ChildEntity);
		verse::entity* GrandChildEntity = UE::SceneGraphUtil::CreateEntity(GrandChildParams);
		if (!TestNotNull(TEXT("Source grandchild entity"), GrandChildEntity))
		{
			return false;
		}

		return OpenPrefabFromRootEntity(RootEntity);
	}

	// -------------------------------------------------------------------------
	// Slate widget traversal utilities
	// -------------------------------------------------------------------------

	/** DFS search — returns the first widget (including Root) matching Pred. */
	static TSharedPtr<SWidget> FindWidget(const TSharedRef<SWidget>& Root, TFunctionRef<bool(const TSharedRef<SWidget>&)> Pred)
	{
		if (Pred(Root))
		{
			return Root;
		}
		// GetAllChildren() is used instead of GetChildren() because SListPanel::GetChildren()
		// returns FNoChildren while bIsRefreshPending is true (set by RebuildList),
		// which would hide all generated STableRow widgets until the next Slate paint tick.
		FChildren* Children = Root->GetAllChildren();
		for (int32 i = 0; i < Children->Num(); ++i)
		{
			if (TSharedPtr<SWidget> Found = FindWidget(Children->GetChildAt(i), Pred))
			{
				return Found;
			}
		}
		return nullptr;
	}

	/** Searches all currently-visible Slate windows for a widget matching Pred. */
	TSharedPtr<SWidget> FindWidgetInAllWindows(TFunctionRef<bool(const TSharedRef<SWidget>&)> Pred)
	{
		TArray<TSharedRef<SWindow>> AllWindows;
		FSlateApplication::Get().GetAllVisibleWindowsOrdered(AllWindows);
		for (const TSharedRef<SWindow>& Window : AllWindows)
		{
			if (TSharedPtr<SWidget> Found = FindWidget(Window, Pred))
			{
				return Found;
			}
		}
		return nullptr;
	}

	/** Returns true if Root or any descendant STextBlock displays exactly Text. */
	static bool WidgetContainsText(const TSharedRef<SWidget>& Root, const FString& Text)
	{
		if (Root->GetTypeAsString() == TEXT("STextBlock"))
		{
			if (StaticCastSharedRef<STextBlock>(Root)->GetText().ToString() == Text)
			{
				return true;
			}
		}
		FChildren* Children = Root->GetAllChildren();
		for (int32 i = 0; i < Children->Num(); ++i)
		{
			if (WidgetContainsText(Children->GetChildAt(i), Text))
			{
				return true;
			}
		}
		return false;
	}

	/**
	 * Adds a component to Entity by traversing the live Slate widget tree:
	 *   1. Finds the "Add Component" SVerseClassCombo (tagged "Entity.AddEntityComponent").
	 *   2. Opens its SComboButton picker dropdown.
	 *   3. Finds the row whose text matches the component class display name.
	 *   4. Sends a synthetic left-click to the row → OnSelectionChanged fires →
	 *      FEntityDetailsDisplayManager::AddComponentToEntityAndDisplay runs.
	 *
	 * Requires the entity to be selected in the editor before calling.
	 * Returns the newly created component, or nullptr if any step fails.
	 */
	verse::component* AddComponentViaUI(verse::entity* Entity, TSubclassOf<verse::component> ComponentClass)
	{
		// Find the SVerseClassCombo tagged "Entity.AddEntityComponent"
		TSharedPtr<SWidget> ComboWidget = FindWidgetInAllWindows([](const TSharedRef<SWidget>& Widget)
		{
			TSharedPtr<FTagMetaData> TagData = Widget->GetMetaData<FTagMetaData>();
			return TagData.IsValid() && TagData->Tag == TEXT("Entity.AddEntityComponent");
		});
		if (!TestTrue(TEXT("AddComponentViaUI: found Add Component SVerseClassCombo"), ComboWidget.IsValid()))
		{
			return nullptr;
		}

		// Simulate a click on the button — this fires SComboButton::OnButtonClicked which
		// calls OnComboBoxOpened, causing SVerseClassCombo::UpdateVerseClassList() to run
		// and populate the picker before the popup is shown.
		TSharedPtr<SWidget> ButtonWidget = FindWidget(ComboWidget.ToSharedRef(), [](const TSharedRef<SWidget>& Widget)
		{
			return Widget->GetTypeAsString() == TEXT("SButton");
		});
		if (!TestTrue(TEXT("AddComponentViaUI: found SButton inside SVerseClassCombo"), ButtonWidget.IsValid()))
		{
			return nullptr;
		}

		// Snapshot visible windows before opening the dropdown
		TArray<TSharedRef<SWindow>> WindowsBefore;
		FSlateApplication::Get().GetAllVisibleWindowsOrdered(WindowsBefore);

		StaticCastSharedPtr<SButton>(ButtonWidget)->SimulateClick();

		// Wait for the popup window to appear
		TSharedPtr<SWindow> PopupWindow;
		FlushUntil([this, &WindowsBefore, &PopupWindow]()
		{
			TArray<TSharedRef<SWindow>> WindowsNow;
			FSlateApplication::Get().GetAllVisibleWindowsOrdered(WindowsNow);
			for (const TSharedRef<SWindow>& Window : WindowsNow)
			{
				if (!WindowsBefore.Contains(Window))
				{
					PopupWindow = Window;
					return true;
				}
			}
			return false;
		});
		if (!TestTrue(TEXT("AddComponentViaUI: picker popup appeared"), PopupWindow.IsValid()))
		{
			return nullptr;
		}

		// Find SListView<FVerseClassComboEntryWrapperPtr> inside the popup.
		// We bypass STableRow generation (which requires non-zero geometry) and work directly
		// with the list view's data model: GetItems() reads from FilteredVerseClassList, which
		// UpdateVerseClassList() populates synchronously via OnComboBoxOpened.
		TSharedPtr<SWidget> ListViewWidget = FindWidget(PopupWindow.ToSharedRef(), [](const TSharedRef<SWidget>& Widget)
		{
			return Widget->GetTypeAsString() == TEXT("SListView<FVerseClassComboEntryWrapperPtr>");
		});
		if (!TestTrue(TEXT("AddComponentViaUI: found SListView in popup"), ListViewWidget.IsValid()))
		{
			return nullptr;
		}

		TSharedPtr<SListView<FVerseClassComboEntryWrapperPtr>> ListView =
			StaticCastSharedPtr<SListView<FVerseClassComboEntryWrapperPtr>>(ListViewWidget);

		// Wait until the registry has populated the class list (broadcasts asynchronously on first use)
		FlushUntil([&ListView]()
		{
			return ListView->GetItems().Num() > 0;
		});

		if (!TestTrue(TEXT("AddComponentViaUI: class list populated"), ListView->GetItems().Num() > 0))
		{
			return nullptr;
		}

		// Find the matching wrapper by class pointer
		FVerseClassComboEntryWrapperPtr MatchingWrapper;
		for (const FVerseClassComboEntryWrapperPtr& Wrapper : ListView->GetItems())
		{
			if (Wrapper.IsValid() && Wrapper->bIsEnabled && Wrapper->WrappedEntry.IsValid()
				&& Wrapper->WrappedEntry->IsClass()
				&& Wrapper->WrappedEntry->GetVerseClass() == ComponentClass)
			{
				MatchingWrapper = Wrapper;
				break;
			}
		}

		if (!MatchingWrapper.IsValid())
		{
			// Log all class entries to help diagnose a mismatch
			for (const FVerseClassComboEntryWrapperPtr& Wrapper : ListView->GetItems())
			{
				if (Wrapper.IsValid() && Wrapper->WrappedEntry.IsValid() && Wrapper->WrappedEntry->IsClass())
				{
					UE_LOG(LogEntityPrefabEditorSlateTests, Warning, TEXT("AddComponentViaUI: list item class='%s'"),
						Wrapper->WrappedEntry->GetVerseClass()
							? *Wrapper->WrappedEntry->GetVerseClass()->GetName()
							: TEXT("(null)"));
				}
			}
		}

		if (!TestTrue(TEXT("AddComponentViaUI: found component class in picker"), MatchingWrapper.IsValid()))
		{
			return nullptr;
		}

		// Trigger selection — fires OnAddVerseClassSelectionChanged → OnVerseClassSelected → adds component
		ListView->SetSelection(MatchingWrapper, ESelectInfo::OnMouseClick);
		FSlateApplication::Get().Tick();

		return Entity->GetComponentByType(ComponentClass);
	}

	/**
	 * Removes Component from Entity by walking the live Slate widget tree:
	 *   1. Selects the entity so toolkit tick calls UpdateTree() on SSubobjectBlueprintEditor.
	 *   2. Finds the first component tree node via SSubobjectEditor::GetRootNodes().
	 *   3. Calls SelectNode() to set the tree selection.
	 *   4. Executes the Delete command via the subobject editor's command list, which routes
	 *      through SSubobjectBlueprintEditor::OnDeleteNodes() →
	 *      USubobjectDataSubsystem::DeleteSubobjects() →
	 *      FEntitySubobjectDataSubsystemAdapter::DeleteSubobjects() →
	 *      UE::SceneGraphAPI::DestroyComponent(), wrapped in FScopedTransaction.
	 */
	void RemoveComponentViaUI(verse::entity* Entity, const verse::component* /*Component*/)
	{
		// Select the entity so the toolkit tick calls UpdateTree() on the subobject editor,
		// populating it with the entity's component rows.
		SelectAndFlush(Entity);

		// Wait until the subobject editor reflects at least one component for the entity.
		FlushUntil([this]()
		{
			return Toolkit->QueryComponentsOnSelectedEntity().Num() > 0;
		});

		// Find the SSubobjectBlueprintEditor widget created by EntityPrefabToolkit.
		TSharedPtr<SWidget> SubobjectEditorWidget = FindWidgetInAllWindows([](const TSharedRef<SWidget>& Widget)
		{
			return Widget->GetTypeAsString() == TEXT("SSubobjectBlueprintEditor");
		});
		if (!TestTrue(TEXT("RemoveComponentViaUI: found SSubobjectBlueprintEditor"), SubobjectEditorWidget.IsValid()))
		{
			return;
		}
		TSharedPtr<SSubobjectEditor> SubobjectEditor = StaticCastSharedPtr<SSubobjectEditor>(SubobjectEditorWidget);

		// The root node represents the entity; its children are the component nodes.
		// Pick the first non-separator child — that is the component we want to remove.
		FSubobjectEditorTreeNodePtrType ComponentNode;
		const TArray<FSubobjectEditorTreeNodePtrType>& RootNodes = SubobjectEditor->GetRootNodes();
		if (TestTrue(TEXT("RemoveComponentViaUI: subobject editor has root nodes"), !RootNodes.IsEmpty()))
		{
			for (const FSubobjectEditorTreeNodePtrType& Child : RootNodes[0]->GetChildren())
			{
				if (Child.IsValid() && !Child->IsSeperator())
				{
					ComponentNode = Child;
					break;
				}
			}
		}
		if (!TestTrue(TEXT("RemoveComponentViaUI: found component tree node"), ComponentNode.IsValid()))
		{
			return;
		}

		// Select the component node so the Delete command can find it via GetSelectedNodes().
		SubobjectEditor->SelectNode(ComponentNode, /*bIsCntrlDown=*/false);
		FSlateApplication::Get().Tick();

		// Execute the Delete command — equivalent to pressing Delete with the component selected.
		// OnDeleteNodes() wraps the deletion in FScopedTransaction (making it undoable) then
		// calls USubobjectDataSubsystem::DeleteSubobjects() which routes through the entity
		// adapter to UE::SceneGraphAPI::DestroyComponent().
		TSharedPtr<FUICommandList> CommandList = SubobjectEditor->GetCommandList();
		if (!TestTrue(TEXT("RemoveComponentViaUI: subobject editor has command list"), CommandList.IsValid()))
		{
			return;
		}
		const TSharedRef<const FUICommandInfo> DeleteCmd = FGenericCommands::Get().Delete.ToSharedRef();
		if (!TestTrue(TEXT("RemoveComponentViaUI: can delete selected component"), CommandList->CanExecuteAction(DeleteCmd)))
		{
			return;
		}
		CommandList->ExecuteAction(DeleteCmd);
		FSlateApplication::Get().Tick();
	}

END_DEFINE_SPEC(FEntityPrefabEditorSlateTestFixture)

void FEntityPrefabEditorSlateTestFixture::Define()
{
	bEnableSkipIfError = true;

	BeforeEach([this]()
	{
		TestContext = MakeUnique<FEntityTestHelpers::FEntityTestContext>(EWorldType::Editor);
		TestWorld   = TestContext->TestWorld;
	});

	AfterEach([this]()
	{
		if (TestPrefab)
		{
			GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->CloseAllEditorsForAsset(TestPrefab);
		}

		Toolkit             = nullptr;
		PrefabRootArchetype = nullptr;

		// Destroy the world BEFORE deleting the prefab asset.  SetupEditorWithPrefab
		// creates a live PrefabInstance in TestWorld whose archetype pointer refers to
		// TestPrefab.  If ForceDeleteObjects runs first it leaves that pointer dangling,
		// and the subsequent CleanupWorld hits CastChecked<verse::entity>(nullptr) and
		// fatally crashes.  Resetting TestContext while TestPrefab is still alive lets
		// CleanupWorld run cleanly; only then is it safe to delete the asset.
		TestContext.Reset();
		TestWorld = nullptr;

		if (!TempAssets.IsEmpty())
		{
			ObjectTools::ForceDeleteObjects(TempAssets, /*bShowConfirmation=*/false);
			TempAssets.Empty();
		}
		TestPrefab = nullptr;
	});

	// ======================================================================
	// Opening the editor
	// ======================================================================

	Describe("Opening the prefab editor", [this]()
	{
		It("Creates a toolkit with the correct root entity", [this]()
		{
			REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/1));

			TestTrue(TEXT("Toolkit reports the root archetype as root"), Toolkit->IsRootEntity(PrefabRootArchetype));

			TestEqual(TEXT("Root archetype has one child entity"), PrefabRootArchetype->GetEntities().Num(), 1);
		});

	});

	// ======================================================================
	// IsRootEntity query
	// ======================================================================

	Describe("IsRootEntity", [this]()
	{
		It("Returns true for the root entity", [this]()
		{
			REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/1));
			TestTrue(TEXT("IsRootEntity returns true for the root"), Toolkit->IsRootEntity(PrefabRootArchetype));
		});

		It("Returns false for a child entity", [this]()
		{
			REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/1));
			verse::entity* PrefabChild = PrefabRootArchetype->GetEntities()[0].Get();
			REQUIRE(TestNotNull("PrefabChild", PrefabChild));
			TestFalse(TEXT("IsRootEntity returns false for a child entity"), Toolkit->IsRootEntity(PrefabChild));
		});
	});

	// ======================================================================
	// Selection model
	//
	// Exercises SelectEntity() → TEDS selection set → QuerySelectedEntities()
	// round-trip inside FEntityPrefabToolkit, with no input events.
	// ======================================================================

	Describe("Selection model", [this]()
	{
		It("Selecting a child entity registers it as the active selection", [this]()
		{
			REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/1));

			REQUIRE(TestEqual("Root has one child", PrefabRootArchetype->GetEntities().Num(), 1));
			verse::entity* PrefabChild = PrefabRootArchetype->GetEntities()[0].Get();
			REQUIRE(TestNotNull("PrefabChild", PrefabChild));

			SelectAndFlush(PrefabChild, FEntityPrefabToolkit::ESelectionType::Replace);

			const TArray<TWeakObjectPtr<verse::entity>> Selection = Toolkit->QuerySelectedEntities();
			REQUIRE(TestEqual(TEXT("One entity selected"), Selection.Num(), 1));
			TestEqual(TEXT("Selected entity is the child"), Selection[0].Get(), PrefabChild);
		});

		It("Passing nullptr to SelectEntity clears the selection", [this]()
		{
			REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/1));

			verse::entity* PrefabChild = PrefabRootArchetype->GetEntities()[0].Get();
			REQUIRE(TestNotNull("PrefabChild", PrefabChild));

			SelectAndFlush(PrefabChild, FEntityPrefabToolkit::ESelectionType::Replace);
			REQUIRE(TestEqual("One entity selected before clear", Toolkit->QuerySelectedEntities().Num(), 1));

			SelectAndFlush(nullptr, FEntityPrefabToolkit::ESelectionType::Replace);

			TestEqual(TEXT("Selection is empty after clearing"), Toolkit->QuerySelectedEntities().Num(), 0);
		});

		It("Appending to an existing selection adds without deselecting", [this]()
		{
			// Set up a prefab with two children so we have two distinct selectable entities
			REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/2));

			REQUIRE(TestEqual("Root has two children", PrefabRootArchetype->GetEntities().Num(), 2));
			verse::entity* FirstChild  = PrefabRootArchetype->GetEntities()[0].Get();
			verse::entity* SecondChild = PrefabRootArchetype->GetEntities()[1].Get();
			REQUIRE(TestNotNull("FirstChild",  FirstChild));
			REQUIRE(TestNotNull("SecondChild", SecondChild));

			SelectAndFlush(FirstChild,  FEntityPrefabToolkit::ESelectionType::Replace);
			SelectAndFlush(SecondChild, FEntityPrefabToolkit::ESelectionType::Append);

			TestEqual(TEXT("Both entities are now selected"), Toolkit->QuerySelectedEntities().Num(), 2);
		});

		It("Selecting the root entity marks it as selected", [this]()
		{
			REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/1));

			SelectAndFlush(PrefabRootArchetype, FEntityPrefabToolkit::ESelectionType::Replace);

			const TArray<TWeakObjectPtr<verse::entity>> Selection = Toolkit->QuerySelectedEntities();
			REQUIRE(TestEqual("One entity selected", Selection.Num(), 1));
			TestTrue(TEXT("Selected entity is the root"), Toolkit->IsRootEntity(Selection[0].Get()));
		});
	});

	// ======================================================================
	// Copy command (FGenericCommands::Copy bound in FEntityPrefabToolkit)
	//
	// Exercises:
	//   FUICommandList::CanExecuteAction()  → CanCopySelectedEntities()
	//   FUICommandList::TryExecuteAction()  → CopySelectedEntities()
	// ======================================================================

	Describe("Copy command", [this]()
	{
		It("Is disabled when the root entity is selected", [this]()
		{
			REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/1));

			SelectAndFlush(PrefabRootArchetype, FEntityPrefabToolkit::ESelectionType::Replace);

			const TSharedRef<FUICommandList>       Commands = Toolkit->GetToolkitCommands();
			const TSharedRef<const FUICommandInfo> Copy     = FGenericCommands::Get().Copy.ToSharedRef();

			TestFalse(TEXT("Copy is disabled for the root entity"), Commands->CanExecuteAction(Copy));
		});

		It("Is enabled when a non-root entity is selected", [this]()
		{
			REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/1));

			verse::entity* PrefabChild = PrefabRootArchetype->GetEntities()[0].Get();
			REQUIRE(TestNotNull("PrefabChild", PrefabChild));

			SelectAndFlush(PrefabChild, FEntityPrefabToolkit::ESelectionType::Replace);

			const TSharedRef<FUICommandList>       Commands = Toolkit->GetToolkitCommands();
			const TSharedRef<const FUICommandInfo> Copy     = FGenericCommands::Get().Copy.ToSharedRef();

			TestTrue(TEXT("Copy is enabled for a child entity"), Commands->CanExecuteAction(Copy));
		});

		It("Executing Copy enables the Paste command", [this]()
		{
			REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/1));

			verse::entity* PrefabChild = PrefabRootArchetype->GetEntities()[0].Get();
			REQUIRE(TestNotNull("PrefabChild", PrefabChild));

			SelectAndFlush(PrefabChild, FEntityPrefabToolkit::ESelectionType::Replace);

			const TSharedRef<FUICommandList>       Commands = Toolkit->GetToolkitCommands();
			const TSharedRef<const FUICommandInfo> Copy     = FGenericCommands::Get().Copy.ToSharedRef();
			const TSharedRef<const FUICommandInfo> Paste    = FGenericCommands::Get().Paste.ToSharedRef();

			REQUIRE(TestTrue("Copy is enabled", Commands->CanExecuteAction(Copy)));
			TestTrue(TEXT("Paste is enabled after Copy"), ExecuteCopyWithRetry(Commands));
		});
	});

	// ======================================================================
	// Cut command (FGenericCommands::Cut bound in FEntityPrefabToolkit)
	//
	// Cut = Copy + Delete, so it is gated on both CanCopySelectedEntities()
	// and CanDeleteSelectedEntities() — disabled for the root entity on both
	// counts, enabled for any deletable, copyable child entity.
	//
	// Exercises:
	//   FUICommandList::CanExecuteAction()  → CanCutSelectedEntities()
	//   FUICommandList::TryExecuteAction()  → CutSelectedEntities()
	// ======================================================================

	Describe("Cut command", [this]()
	{
		It("Is disabled when the root entity is selected", [this]()
		{
			REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/1));

			SelectAndFlush(PrefabRootArchetype, FEntityPrefabToolkit::ESelectionType::Replace);

			const TSharedRef<FUICommandList>       Commands = Toolkit->GetToolkitCommands();
			const TSharedRef<const FUICommandInfo> Cut      = FGenericCommands::Get().Cut.ToSharedRef();

			TestFalse(TEXT("Cut is disabled for the root entity"), Commands->CanExecuteAction(Cut));
		});

		It("Is enabled when a non-root entity is selected", [this]()
		{
			REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/1));

			verse::entity* PrefabChild = PrefabRootArchetype->GetEntities()[0].Get();
			REQUIRE(TestNotNull("PrefabChild", PrefabChild));

			SelectAndFlush(PrefabChild, FEntityPrefabToolkit::ESelectionType::Replace);

			const TSharedRef<FUICommandList>       Commands = Toolkit->GetToolkitCommands();
			const TSharedRef<const FUICommandInfo> Cut      = FGenericCommands::Get().Cut.ToSharedRef();

			TestTrue(TEXT("Cut is enabled for a child entity"), Commands->CanExecuteAction(Cut));
		});

		It("Executing Cut removes the selected entity from the prefab hierarchy", [this]()
		{
			REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/1));

			verse::entity* PrefabChild = PrefabRootArchetype->GetEntities()[0].Get();
			REQUIRE(TestNotNull("PrefabChild", PrefabChild));

			SelectAndFlush(PrefabChild, FEntityPrefabToolkit::ESelectionType::Replace);

			const TSharedRef<FUICommandList>       Commands = Toolkit->GetToolkitCommands();
			const TSharedRef<const FUICommandInfo> Cut      = FGenericCommands::Get().Cut.ToSharedRef();

			REQUIRE(TestTrue("Cut is enabled", Commands->CanExecuteAction(Cut)));
			Commands->TryExecuteAction(Cut);

			TestEqual(TEXT("Root entity has no children after Cut"), PrefabRootArchetype->GetEntities().Num(), 0);
		});
	});

	// ======================================================================
	// Paste command (FGenericCommands::Paste bound in FEntityPrefabToolkit)
	//
	// CanPasteCopiedEntities() checks whether the clipboard starts with
	// "Begin ElementGroup", which is written by CopySelectedEntities() via
	// the typed-element copy infrastructure.
	//
	// Exercises:
	//   FUICommandList::CanExecuteAction()  → CanPasteCopiedEntities()
	//   FUICommandList::TryExecuteAction()  → PasteSelectedEntities()
	// ======================================================================

	Describe("Paste command", [this]()
	{
		It("Is disabled when the clipboard does not contain entity data", [this]()
		{
			REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/1));

			// Ensure the clipboard does not carry a stale copy result from a previous test.
			FPlatformApplicationMisc::ClipboardCopy(TEXT(""));

			const TSharedRef<FUICommandList>       Commands = Toolkit->GetToolkitCommands();
			const TSharedRef<const FUICommandInfo> Paste    = FGenericCommands::Get().Paste.ToSharedRef();

			TestFalse(TEXT("Paste is disabled when clipboard is empty"), Commands->CanExecuteAction(Paste));
		});

		It("Is enabled after a child entity has been copied", [this]()
		{
			REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/1));

			verse::entity* PrefabChild = PrefabRootArchetype->GetEntities()[0].Get();
			REQUIRE(TestNotNull("PrefabChild", PrefabChild));

			SelectAndFlush(PrefabChild, FEntityPrefabToolkit::ESelectionType::Replace);

			const TSharedRef<FUICommandList>       Commands = Toolkit->GetToolkitCommands();
			const TSharedRef<const FUICommandInfo> Copy     = FGenericCommands::Get().Copy.ToSharedRef();
			const TSharedRef<const FUICommandInfo> Paste    = FGenericCommands::Get().Paste.ToSharedRef();

			REQUIRE(TestTrue("Copy is enabled", Commands->CanExecuteAction(Copy)));
			Commands->TryExecuteAction(Copy);

			TestTrue(TEXT("Paste is enabled after Copy"), Commands->CanExecuteAction(Paste));
		});

		It("Executing Paste adds a child entity under the prefab root", [this]()
		{
			REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/1));

			verse::entity* PrefabChild = PrefabRootArchetype->GetEntities()[0].Get();
			REQUIRE(TestNotNull("PrefabChild", PrefabChild));

			SelectAndFlush(PrefabChild, FEntityPrefabToolkit::ESelectionType::Replace);

			const TSharedRef<FUICommandList>       Commands = Toolkit->GetToolkitCommands();
			const TSharedRef<const FUICommandInfo> Copy     = FGenericCommands::Get().Copy.ToSharedRef();
			const TSharedRef<const FUICommandInfo> Paste    = FGenericCommands::Get().Paste.ToSharedRef();

			REQUIRE(TestTrue("Copy is enabled", Commands->CanExecuteAction(Copy)));
			REQUIRE(TestTrue("Paste is enabled after Copy", ExecuteCopyWithRetry(Commands)));

			const int32 ChildCountBefore = PrefabRootArchetype->GetEntities().Num();
			Commands->TryExecuteAction(Paste);
			// Tick until the pasted entity appears in the hierarchy.
			FlushUntil([this, ChildCountBefore]()
			{
				return PrefabRootArchetype->GetEntities().Num() > ChildCountBefore;
			});

			TestEqual(TEXT("Root entity has one additional child after Paste"), PrefabRootArchetype->GetEntities().Num(), ChildCountBefore + 1);
		});

		It("Cut then Paste restores the entity under the root", [this]()
		{
			// TODO: for proxies, PasteSelectedEntities() emits "unresolved reference" warnings because
			// the clipboard data encodes the original entity's package path, which becomes
			// stale after paste creates a new entity with a freshly generated name.
			// PasteSelectedEntities() / CopySelectedEntities() should strip or remap those
			// back-references when writing to the clipboard.
			if (UE::SceneGraph::AreEntityProxyActorsEnabled())
			{
				AddExpectedError(TEXT("unresolved reference"), EAutomationExpectedErrorFlags::Contains, 0);
			}

			REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/1));

			verse::entity* PrefabChild = PrefabRootArchetype->GetEntities()[0].Get();
			REQUIRE(TestNotNull("PrefabChild", PrefabChild));

			SelectAndFlush(PrefabChild, FEntityPrefabToolkit::ESelectionType::Replace);

			const TSharedRef<FUICommandList>       Commands = Toolkit->GetToolkitCommands();
			const TSharedRef<const FUICommandInfo> Cut      = FGenericCommands::Get().Cut.ToSharedRef();
			const TSharedRef<const FUICommandInfo> Paste    = FGenericCommands::Get().Paste.ToSharedRef();

			// Pre-clear so CanExecuteAction(Paste) after Cut is a reliable indicator
			// rather than true from a previous test's stale clipboard data.
			FPlatformApplicationMisc::ClipboardCopy(TEXT(""));
			REQUIRE(TestTrue("Cut is enabled", Commands->CanExecuteAction(Cut)));
			Commands->TryExecuteAction(Cut);
			REQUIRE(TestEqual("Zero children after Cut", PrefabRootArchetype->GetEntities().Num(), 0));

			REQUIRE(TestTrue("Paste is enabled after Cut", Commands->CanExecuteAction(Paste)));
			Commands->TryExecuteAction(Paste);
			FlushUntil([this]() { return PrefabRootArchetype->GetEntities().Num() > 0; });

			TestEqual(TEXT("Root has one child after Paste"), PrefabRootArchetype->GetEntities().Num(), 1);
		});

		It("Executing Paste preserves the copied entity's child hierarchy", [this]()
		{
			REQUIRE(SetupEditorWithNestedPrefab());

			// Starting state: Root → Child → GrandChild
			REQUIRE(TestEqual("Root has one child", PrefabRootArchetype->GetEntities().Num(), 1));
			verse::entity* PrefabChild = PrefabRootArchetype->GetEntities()[0].Get();
			REQUIRE(TestNotNull("PrefabChild", PrefabChild));
			const int32 GrandChildCount = PrefabChild->GetEntities().Num();
			REQUIRE(TestEqual("Child has one grandchild", GrandChildCount, 1));

			SelectAndFlush(PrefabChild, FEntityPrefabToolkit::ESelectionType::Replace);

			const TSharedRef<FUICommandList>       Commands = Toolkit->GetToolkitCommands();
			const TSharedRef<const FUICommandInfo> Copy     = FGenericCommands::Get().Copy.ToSharedRef();
			const TSharedRef<const FUICommandInfo> Paste    = FGenericCommands::Get().Paste.ToSharedRef();

			REQUIRE(TestTrue("Copy is enabled", Commands->CanExecuteAction(Copy)));
			REQUIRE(TestTrue("Paste is enabled after Copy", ExecuteCopyWithRetry(Commands)));

			const int32 ChildCountBefore = PrefabRootArchetype->GetEntities().Num();
			Commands->TryExecuteAction(Paste);
			FlushUntil([this, ChildCountBefore]()
			{
				return PrefabRootArchetype->GetEntities().Num() > ChildCountBefore;
			});

			REQUIRE(TestEqual("Root has two children after Paste", PrefabRootArchetype->GetEntities().Num(), 2));

			// Find the pasted entity — whichever child is not the original PrefabChild
			verse::entity* PastedChild = nullptr;
			for (const TNonNullPtr<verse::entity>& Child : PrefabRootArchetype->GetEntities())
			{
				if (Child.Get() != PrefabChild)
				{
					PastedChild = Child.Get();
					break;
				}
			}
			TestNotNull(TEXT("Pasted child found"), PastedChild);
			if (!PastedChild)
			{
				return;
			}

			TestEqual(TEXT("Pasted entity preserves the same number of grandchildren"), PastedChild->GetEntities().Num(), GrandChildCount);
		});
	});

	// ======================================================================
	// Rename command (FGenericCommands::Rename bound in FEntityPrefabToolkit)
	//
	// RenameSelectedEntities() opens an inline rename widget that cannot be
	// driven synchronously from a test.  These tests therefore only verify
	// CanExecuteAction() — the predicate that gates the rename affordance in
	// the outliner context menu and toolbar.
	//
	// Exercises:
	//   FUICommandList::CanExecuteAction()  → CanRenameSelectedEntities()
	// ======================================================================

	Describe("Rename command", [this]()
	{
		It("Is disabled when the root entity is selected", [this]()
		{
			REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/1));

			SelectAndFlush(PrefabRootArchetype, FEntityPrefabToolkit::ESelectionType::Replace);

			const TSharedRef<FUICommandList>       Commands = Toolkit->GetToolkitCommands();
			const TSharedRef<const FUICommandInfo> Rename   = FGenericCommands::Get().Rename.ToSharedRef();

			TestFalse(TEXT("Rename is disabled for the root entity"), Commands->CanExecuteAction(Rename));
		});

		It("Is disabled when multiple entities are selected", [this]()
		{
			REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/2));

			verse::entity* FirstChild  = PrefabRootArchetype->GetEntities()[0].Get();
			verse::entity* SecondChild = PrefabRootArchetype->GetEntities()[1].Get();
			REQUIRE(TestNotNull("FirstChild",  FirstChild));
			REQUIRE(TestNotNull("SecondChild", SecondChild));

			SelectAndFlush(FirstChild,  FEntityPrefabToolkit::ESelectionType::Replace);
			SelectAndFlush(SecondChild, FEntityPrefabToolkit::ESelectionType::Append);

			const TSharedRef<FUICommandList>       Commands = Toolkit->GetToolkitCommands();
			const TSharedRef<const FUICommandInfo> Rename   = FGenericCommands::Get().Rename.ToSharedRef();

			TestFalse(TEXT("Rename is disabled when multiple entities are selected"), Commands->CanExecuteAction(Rename));
		});

		It("Is enabled when a single non-root entity is selected", [this]()
		{
			REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/1));

			verse::entity* PrefabChild = PrefabRootArchetype->GetEntities()[0].Get();
			REQUIRE(TestNotNull("PrefabChild", PrefabChild));

			SelectAndFlush(PrefabChild, FEntityPrefabToolkit::ESelectionType::Replace);

			const TSharedRef<FUICommandList>       Commands = Toolkit->GetToolkitCommands();
			const TSharedRef<const FUICommandInfo> Rename   = FGenericCommands::Get().Rename.ToSharedRef();

			TestTrue(TEXT("Rename is enabled for a single non-root entity"), Commands->CanExecuteAction(Rename));
		});
	});

	// ======================================================================
	// Adding a child entity
	//
	// CreateEntityNative<verse::entity>() adds a child entity directly to
	// an archetype entity without going through UWorld or the full scene-
	// graph lifecycle — this is the correct approach for archetype mutations
	// inside the prefab editor.
	// ======================================================================

	Describe("Adding a child entity", [this]()
	{
		It("Increases the root entity's child count", [this]()
		{
			REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/1));

			const int32 ChildCountBefore = PrefabRootArchetype->GetEntities().Num();
			PrefabRootArchetype->CreateEntityNative<verse::entity>(FName("AddedChild"));

			TestEqual(TEXT("Root has one additional child after CreateEntityNative"), PrefabRootArchetype->GetEntities().Num(), ChildCountBefore + 1);
		});

		It("The new child entity is not considered the root", [this]()
		{
			REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/0));

			PrefabRootArchetype->CreateEntityNative<verse::entity>(FName("AddedChild"));

			REQUIRE(TestEqual("Root has one child", PrefabRootArchetype->GetEntities().Num(), 1));
			verse::entity* AddedChild = PrefabRootArchetype->GetEntities()[0].Get();
			REQUIRE(TestNotNull("AddedChild", AddedChild));

			TestFalse(TEXT("Newly created child entity is not the root"), Toolkit->IsRootEntity(AddedChild));
		});

	});

	// ======================================================================
	// API vs UI iteration
	//
	// The following Describe blocks are iterated across two implementations:
	//   API — direct SceneGraph API calls (CreateComponent/DestroyComponent/
	//          DeleteEntities_UIAction/DuplicateEntity), each wrapped in an
	//          explicit FScopedTransaction so undo/redo targets the correct
	//          transaction record.
	//   UI  — toolkit command list (Delete/Duplicate) and Slate widget
	//          traversal (AddComponentViaUI/RemoveComponentViaUI), where the
	//          toolkit or the subobject editor opens transactions internally.
	//
	// Toolkit-only tests (CanExecute checks, clipboard Cut/Paste undo) run in
	// both iterations identically — redundant but architecturally consistent.
	// ======================================================================

	Describe(
		{
			"API",
			"UI",
		},
		[this](int32 Iteration)
	{
		static IConsoleVariable* CVarAPI = IConsoleManager::Get().FindConsoleVariable(TEXT("EntityPrefabEditorSlateTests.EnableAPIIteration"));
		static IConsoleVariable* CVarUI  = IConsoleManager::Get().FindConsoleVariable(TEXT("EntityPrefabEditorSlateTests.EnableUIIteration"));

		if (Iteration == 0 && (!CVarAPI || CVarAPI->GetInt() == 0))
		{
			UE_LOG(LogEntityPrefabEditorSlateTests, Log, TEXT("API iteration disabled by EntityPrefabEditorSlateTests.EnableAPIIteration"));
			return; // No It() calls registered → scope auto-pruned
		}
		if (Iteration == 1 && (!CVarUI || CVarUI->GetInt() == 0))
		{
			UE_LOG(LogEntityPrefabEditorSlateTests, Log, TEXT("UI iteration disabled by EntityPrefabEditorSlateTests.EnableUIIteration"));
			return; // No It() calls registered → scope auto-pruned
		}

		BeforeEach([this, Iteration]()
		{
			switch (Iteration)
			{
				case 0: // API — direct SceneGraph calls wrapped in FScopedTransaction
					DeleteEntityFunc = [this](verse::entity* Entity)
					{
						FScopedTransaction T(LOCTEXT("DeleteEntity", "Delete Entity"));
						UE::SceneGraphEditorUtil::FDeleteEntitiesActionOptions Options;
						Options.bWarnAboutReferences = false;
						TArray<TNotNull<verse::entity*>> Entities;
						Entities.Add(Entity);
						UE::SceneGraphEditorUtil::DeleteEntities_UIAction(Entities, Options);
					};
					DuplicateEntityFunc = [this](verse::entity* Entity)
					{
						FScopedTransaction T(LOCTEXT("DuplicateEntity", "Duplicate Entity"));
						UE::SceneGraphUtil::DuplicateEntity(Entity);
					};
					AddComponentFunc = [this](verse::entity* Entity, TSubclassOf<verse::component> ComponentClass) -> verse::component*
					{
						FScopedTransaction T(LOCTEXT("AddComponent", "Add Component"));
						return UE::SceneGraphAPI::CreateComponent(Entity, ComponentClass);
					};
					RemoveComponentFunc = [this](verse::entity* Entity, const verse::component* Component)
					{
						FScopedTransaction T(LOCTEXT("RemoveComponent", "Remove Component"));
						UE::SceneGraphAPI::DestroyComponent(Entity, const_cast<verse::component*>(Component));
					};
					break;
				case 1: // UI — toolkit command bindings and Slate widget traversal
					DeleteEntityFunc = [this](verse::entity* Entity)
					{
						SelectAndFlush(Entity);
						Toolkit->GetToolkitCommands()->TryExecuteAction(FGenericCommands::Get().Delete.ToSharedRef());
					};
					DuplicateEntityFunc = [this](verse::entity* Entity)
					{
						SelectAndFlush(Entity);
						Toolkit->GetToolkitCommands()->TryExecuteAction(FGenericCommands::Get().Duplicate.ToSharedRef());
					};
					AddComponentFunc = [this](verse::entity* Entity, TSubclassOf<verse::component> ComponentClass) -> verse::component*
					{
						return AddComponentViaUI(Entity, ComponentClass);
					};
					RemoveComponentFunc = [this](verse::entity* Entity, const verse::component* Component)
					{
						RemoveComponentViaUI(Entity, const_cast<verse::component*>(Component));
					};
					break;
			}
		});

		AfterEach([this]()
		{
			DeleteEntityFunc    = nullptr;
			DuplicateEntityFunc = nullptr;
			AddComponentFunc    = nullptr;
			RemoveComponentFunc = nullptr;
		});

		// ======================================================================
		// Delete command (FGenericCommands::Delete bound in FEntityPrefabToolkit)
		// ======================================================================

		Describe("Delete command", [this]()
		{
			It("Is disabled when the root entity is selected", [this]()
			{
				REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/1));

				SelectAndFlush(PrefabRootArchetype, FEntityPrefabToolkit::ESelectionType::Replace);

				const TSharedRef<FUICommandList>       Commands = Toolkit->GetToolkitCommands();
				const TSharedRef<const FUICommandInfo> Delete   = FGenericCommands::Get().Delete.ToSharedRef();

				TestFalse(TEXT("Delete is disabled for the root entity"), Commands->CanExecuteAction(Delete));
			});

			It("Is enabled when a non-root entity is selected", [this]()
			{
				REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/1));

				verse::entity* PrefabChild = PrefabRootArchetype->GetEntities()[0].Get();
				REQUIRE(TestNotNull("PrefabChild", PrefabChild));

				SelectAndFlush(PrefabChild, FEntityPrefabToolkit::ESelectionType::Replace);

				const TSharedRef<FUICommandList>       Commands = Toolkit->GetToolkitCommands();
				const TSharedRef<const FUICommandInfo> Delete   = FGenericCommands::Get().Delete.ToSharedRef();

				TestTrue(TEXT("Delete is enabled for a child entity"), Commands->CanExecuteAction(Delete));
			});

			It("Executing Delete with multiple entities selected removes all of them", [this]()
			{
				REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/2));

				verse::entity* FirstChild  = PrefabRootArchetype->GetEntities()[0].Get();
				verse::entity* SecondChild = PrefabRootArchetype->GetEntities()[1].Get();
				REQUIRE(TestNotNull("FirstChild",  FirstChild));
				REQUIRE(TestNotNull("SecondChild", SecondChild));

				SelectAndFlush(FirstChild,  FEntityPrefabToolkit::ESelectionType::Replace);
				SelectAndFlush(SecondChild, FEntityPrefabToolkit::ESelectionType::Append);

				const TSharedRef<FUICommandList>       Commands = Toolkit->GetToolkitCommands();
				const TSharedRef<const FUICommandInfo> Delete   = FGenericCommands::Get().Delete.ToSharedRef();

				REQUIRE(TestTrue("Delete is enabled with multiple children selected", Commands->CanExecuteAction(Delete)));
				Commands->TryExecuteAction(Delete);

				TestEqual(TEXT("Root has no children after deleting both"), PrefabRootArchetype->GetEntities().Num(), 0);
			});

			It("Selects the parent entity after the selected child is deleted", [this]()
			{
				REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/1));

				verse::entity* PrefabChild = PrefabRootArchetype->GetEntities()[0].Get();
				REQUIRE(TestNotNull("PrefabChild", PrefabChild));

				SelectAndFlush(PrefabChild, FEntityPrefabToolkit::ESelectionType::Replace);
				REQUIRE(TestEqual("One entity selected before delete", Toolkit->QuerySelectedEntities().Num(), 1));

				const TSharedRef<FUICommandList>       Commands = Toolkit->GetToolkitCommands();
				const TSharedRef<const FUICommandInfo> Delete   = FGenericCommands::Get().Delete.ToSharedRef();

				REQUIRE(TestTrue("Delete is enabled", Commands->CanExecuteAction(Delete)));
				Commands->TryExecuteAction(Delete);

				// DeleteSelectedEntities() calls SelectEntity(SharedParentEntity) after deletion,
				// so the root entity becomes the new selection. Tick until TEDS propagates.
				FlushUntil([this]() { return Toolkit->QuerySelectedEntities().Num() == 1; });

				const TArray<TWeakObjectPtr<verse::entity>> Selected = Toolkit->QuerySelectedEntities();
				REQUIRE(TestEqual("Exactly one entity is selected after delete", Selected.Num(), 1));
				TestEqual(TEXT("The parent (root) entity is selected after deleting the child"), Selected[0].Get(), PrefabRootArchetype);
			});

			It("Executing Delete removes the selected entity from the prefab hierarchy", [this]()
			{
				REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/1));

				verse::entity* PrefabChild = PrefabRootArchetype->GetEntities()[0].Get();
				REQUIRE(TestNotNull("PrefabChild", PrefabChild));

				DeleteEntityFunc(PrefabChild);

				TestEqual(TEXT("Root entity has no children after Delete"), PrefabRootArchetype->GetEntities().Num(), 0);
			});

			It("Executing Delete removes the selected entity's entire subtree", [this]()
			{
				REQUIRE(SetupEditorWithNestedPrefab());

				REQUIRE(TestEqual("Root has one child", PrefabRootArchetype->GetEntities().Num(), 1));
				verse::entity* PrefabChild = PrefabRootArchetype->GetEntities()[0].Get();
				REQUIRE(TestNotNull("PrefabChild", PrefabChild));
				REQUIRE(TestEqual("Child has one grandchild", PrefabChild->GetEntities().Num(), 1));

				DeleteEntityFunc(PrefabChild);

				TestEqual(TEXT("Root has no children after deleting the child subtree"), PrefabRootArchetype->GetEntities().Num(), 0);
			});
		});

		// ======================================================================
		// Duplicate command (FGenericCommands::Duplicate bound in FEntityPrefabToolkit)
		// ======================================================================

		Describe("Duplicate command", [this]()
		{
			It("Is disabled when the root entity is selected", [this]()
			{
				REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/1));

				SelectAndFlush(PrefabRootArchetype, FEntityPrefabToolkit::ESelectionType::Replace);

				const TSharedRef<FUICommandList>       Commands  = Toolkit->GetToolkitCommands();
				const TSharedRef<const FUICommandInfo> Duplicate = FGenericCommands::Get().Duplicate.ToSharedRef();

				TestFalse(TEXT("Duplicate is disabled for the root entity"), Commands->CanExecuteAction(Duplicate));
			});

			It("Is enabled when a non-root entity is selected", [this]()
			{
				REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/1));

				verse::entity* PrefabChild = PrefabRootArchetype->GetEntities()[0].Get();
				REQUIRE(TestNotNull("PrefabChild", PrefabChild));

				SelectAndFlush(PrefabChild, FEntityPrefabToolkit::ESelectionType::Replace);

				const TSharedRef<FUICommandList>       Commands  = Toolkit->GetToolkitCommands();
				const TSharedRef<const FUICommandInfo> Duplicate = FGenericCommands::Get().Duplicate.ToSharedRef();

				TestTrue(TEXT("Duplicate is enabled for a child entity"), Commands->CanExecuteAction(Duplicate));
			});

			It("Executing Duplicate adds a sibling entity under the same parent", [this]()
			{
				REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/1));

				verse::entity* PrefabChild = PrefabRootArchetype->GetEntities()[0].Get();
				REQUIRE(TestNotNull("PrefabChild", PrefabChild));

				const int32 ChildCountBefore = PrefabRootArchetype->GetEntities().Num();

				DuplicateEntityFunc(PrefabChild);

				TestEqual(TEXT("Root entity has one additional child after Duplicate"), PrefabRootArchetype->GetEntities().Num(), ChildCountBefore + 1);
			});

			It("Executing Duplicate preserves the entity's own child hierarchy", [this]()
			{
				REQUIRE(SetupEditorWithNestedPrefab());

				// Starting state: Root → Child → GrandChild
				REQUIRE(TestEqual("Root has one child", PrefabRootArchetype->GetEntities().Num(), 1));
				verse::entity* PrefabChild = PrefabRootArchetype->GetEntities()[0].Get();
				REQUIRE(TestNotNull("PrefabChild", PrefabChild));
				const int32 GrandChildCount = PrefabChild->GetEntities().Num();
				REQUIRE(TestEqual("Child has one grandchild", GrandChildCount, 1));

				DuplicateEntityFunc(PrefabChild);

				REQUIRE(TestEqual("Root has two children after Duplicate", PrefabRootArchetype->GetEntities().Num(), 2));

				// Find the newly created sibling (whichever child isn't PrefabChild)
				verse::entity* DuplicateChild = nullptr;
				for (const TNonNullPtr<verse::entity>& Child : PrefabRootArchetype->GetEntities())
				{
					if (Child.Get() != PrefabChild)
					{
						DuplicateChild = Child.Get();
						break;
					}
				}
				TestNotNull(TEXT("Duplicate child found"), DuplicateChild);
				if (!DuplicateChild)
				{
					return;
				}

				TestEqual(TEXT("Duplicate preserves the same number of grandchildren"), DuplicateChild->GetEntities().Num(), GrandChildCount);
			});
		});

		// ======================================================================
		// Undo and Redo
		//
		// Delete and Duplicate both wrap their mutations in FScopedTransaction.
		// These tests verify that GEditor->UndoTransaction() / RedoTransaction()
		// correctly restore the prefab hierarchy.
		//
		// Cut/Paste undo tests rely on the clipboard infrastructure and run
		// identically in both API and UI iterations.
		// ======================================================================

		Describe("Undo and Redo", [this]()
		{
			It("Undo after Cut restores the deleted entity", [this]()
			{
				REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/1));

				verse::entity* PrefabChild = PrefabRootArchetype->GetEntities()[0].Get();
				REQUIRE(TestNotNull("PrefabChild", PrefabChild));

				SelectAndFlush(PrefabChild, FEntityPrefabToolkit::ESelectionType::Replace);

				const TSharedRef<FUICommandList>       Commands = Toolkit->GetToolkitCommands();
				const TSharedRef<const FUICommandInfo> Cut      = FGenericCommands::Get().Cut.ToSharedRef();

				REQUIRE(TestTrue("Cut is enabled", Commands->CanExecuteAction(Cut)));
				Commands->TryExecuteAction(Cut);
				REQUIRE(TestEqual("Zero children after Cut", PrefabRootArchetype->GetEntities().Num(), 0));

				GEditor->UndoTransaction();
				FlushUntil([this]() { return PrefabRootArchetype->GetEntities().Num() == 1; });

				TestEqual(TEXT("One child restored after Undo"), PrefabRootArchetype->GetEntities().Num(), 1);
			});

			It("Undo after Paste removes the pasted entity", [this]()
			{
				REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/1));

				verse::entity* PrefabChild = PrefabRootArchetype->GetEntities()[0].Get();
				REQUIRE(TestNotNull("PrefabChild", PrefabChild));

				SelectAndFlush(PrefabChild, FEntityPrefabToolkit::ESelectionType::Replace);

				const TSharedRef<FUICommandList>       Commands = Toolkit->GetToolkitCommands();
				const TSharedRef<const FUICommandInfo> Copy     = FGenericCommands::Get().Copy.ToSharedRef();
				const TSharedRef<const FUICommandInfo> Paste    = FGenericCommands::Get().Paste.ToSharedRef();

				REQUIRE(TestTrue("Copy is enabled", Commands->CanExecuteAction(Copy)));
				Commands->TryExecuteAction(Copy);
				REQUIRE(TestTrue("Paste is enabled after Copy", Commands->CanExecuteAction(Paste)));

				const int32 ChildCountBefore = PrefabRootArchetype->GetEntities().Num();
				Commands->TryExecuteAction(Paste);
				FlushUntil([this, ChildCountBefore]()
				{
					return PrefabRootArchetype->GetEntities().Num() > ChildCountBefore;
				});
				REQUIRE(TestEqual("One additional child after Paste", PrefabRootArchetype->GetEntities().Num(), ChildCountBefore + 1));

				GEditor->UndoTransaction();
				FlushUntil([this, ChildCountBefore]()
				{
					return PrefabRootArchetype->GetEntities().Num() == ChildCountBefore;
				});

				TestEqual(TEXT("Child count restored to original after Undo"), PrefabRootArchetype->GetEntities().Num(), ChildCountBefore);
			});

			It("Undo after Delete restores the deleted entity", [this]()
			{
				REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/1));

				verse::entity* PrefabChild = PrefabRootArchetype->GetEntities()[0].Get();
				REQUIRE(TestNotNull("PrefabChild", PrefabChild));

				DeleteEntityFunc(PrefabChild);
				REQUIRE(TestEqual("Zero children after Delete", PrefabRootArchetype->GetEntities().Num(), 0));

				GEditor->UndoTransaction();
				FlushUntil([this]() { return PrefabRootArchetype->GetEntities().Num() == 1; });

				TestEqual(TEXT("One child restored after Undo"), PrefabRootArchetype->GetEntities().Num(), 1);
			});

			It("Undo after Duplicate removes the duplicate", [this]()
			{
				REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/1));

				verse::entity* PrefabChild = PrefabRootArchetype->GetEntities()[0].Get();
				REQUIRE(TestNotNull("PrefabChild", PrefabChild));

				DuplicateEntityFunc(PrefabChild);
				REQUIRE(TestEqual("Two children after Duplicate", PrefabRootArchetype->GetEntities().Num(), 2));

				GEditor->UndoTransaction();
				FlushUntil([this]() { return PrefabRootArchetype->GetEntities().Num() == 1; });

				TestEqual(TEXT("One child after Undo removes the duplicate"), PrefabRootArchetype->GetEntities().Num(), 1);
			});

			It("Redo after an undone Delete removes the entity again", [this]()
			{
				REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/1));

				verse::entity* PrefabChild = PrefabRootArchetype->GetEntities()[0].Get();
				REQUIRE(TestNotNull("PrefabChild", PrefabChild));

				DeleteEntityFunc(PrefabChild);
				REQUIRE(TestEqual("Zero children after Delete", PrefabRootArchetype->GetEntities().Num(), 0));

				GEditor->UndoTransaction();
				FlushUntil([this]() { return PrefabRootArchetype->GetEntities().Num() == 1; });
				REQUIRE(TestEqual("One child restored after Undo", PrefabRootArchetype->GetEntities().Num(), 1));

				GEditor->RedoTransaction();
				FlushUntil([this]() { return PrefabRootArchetype->GetEntities().Num() == 0; });

				TestEqual(TEXT("Zero children after Redo"), PrefabRootArchetype->GetEntities().Num(), 0);
			});
		});

		// ======================================================================
		// Component operations
		//
		// Each iteration runs the same test matrix with a different add/remove
		// implementation:
		//   API — UE::SceneGraphAPI::CreateComponent / DestroyComponent, wrapped in
		//         FScopedTransaction so undo/redo targets the correct record.
		//   UI  — AddComponentViaUI / RemoveComponentViaUI, which walk the live Slate
		//         widget tree; each call goes through FEntityDetailsDisplayManager
		//         which opens its own transaction.
		//
		// No CVar overrides are needed: with card layout disabled (the default,
		// SceneGraph.EnableCardLayout = 0), GetSubobjectEditorContextObject() returns
		// the entity directly even when proxy actors are enabled.
		// ======================================================================

		Describe("Component operations", [this]()
		{
			It("Only non-hidden components are reflected in the subobject editor", [this]()
			{
				REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/0));

				SelectAndFlush(PrefabRootArchetype);

				const int32 CountBefore = Toolkit->QueryComponentsOnSelectedEntity().Num();
				// hidden_in_editor_prefab_test_component has CLASS_Hidden so it is filtered
				// out of the class picker — add it via the direct API in both iterations.
				UE::SceneGraphAPI::CreateComponent<verse::hidden_in_editor_prefab_test_component>(PrefabRootArchetype);
				AddComponentFunc(PrefabRootArchetype, verse::prefab_test_component::StaticClass());

				// Wait for the visible component to appear — this guarantees the pipeline has
				// fully flushed, making the hidden-component check meaningful.
				FlushUntil([this, CountBefore]()
				{
					return Toolkit->QueryComponentsOnSelectedEntity().Num() != CountBefore;
				});

				TestTrue(TEXT("Subobject editor shows the visible component"),
					Toolkit->QueryComponentsOnSelectedEntity().ContainsByPredicate([](const TWeakObjectPtr<verse::component>& C)
					{
						return C.IsValid() && C->IsA<verse::prefab_test_component>();
					}));
				TestFalse(TEXT("Subobject editor does not show the hidden-in-editor component"),
					Toolkit->QueryComponentsOnSelectedEntity().ContainsByPredicate([](const TWeakObjectPtr<verse::component>& C)
					{
						return C.IsValid() && C->IsA<verse::hidden_in_editor_prefab_test_component>();
					}));
			});

			It("Removing a component is reflected in the subobject editor", [this]()
			{
				REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/0));

				SelectAndFlush(PrefabRootArchetype);

				verse::component* Comp = AddComponentFunc(PrefabRootArchetype, verse::prefab_test_component::StaticClass());
				REQUIRE(TestNotNull(TEXT("Component created"), Comp));

				const int32 CountBeforeAdd = Toolkit->QueryComponentsOnSelectedEntity().Num();
				FlushUntil([this, CountBeforeAdd]()
				{
					return Toolkit->QueryComponentsOnSelectedEntity().Num() != CountBeforeAdd;
				});
				REQUIRE(TestTrue(TEXT("Component visible before removal"), Toolkit->QueryComponentsOnSelectedEntity().Num() > CountBeforeAdd));

				const int32 CountBeforeRemove = Toolkit->QueryComponentsOnSelectedEntity().Num();
				RemoveComponentFunc(PrefabRootArchetype, Comp);

				FlushUntil([this, CountBeforeRemove]()
				{
					return Toolkit->QueryComponentsOnSelectedEntity().Num() != CountBeforeRemove;
				});

				TestFalse(TEXT("Subobject editor no longer shows the removed component"),
					Toolkit->QueryComponentsOnSelectedEntity().ContainsByPredicate([](const TWeakObjectPtr<verse::component>& C)
					{
						return C.IsValid() && C->IsA<verse::prefab_test_component>();
					}));
			});

			It("Undo after adding a component removes it from the subobject editor", [this]()
			{
				REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/0));
				SelectAndFlush(PrefabRootArchetype);

				const int32 CountBefore = Toolkit->QueryComponentsOnSelectedEntity().Num();
				AddComponentFunc(PrefabRootArchetype, verse::prefab_test_component::StaticClass());

				FlushUntil([this, CountBefore]()
				{
					return Toolkit->QueryComponentsOnSelectedEntity().Num() != CountBefore;
				});
				REQUIRE(TestEqual(TEXT("Component visible after add"), Toolkit->QueryComponentsOnSelectedEntity().Num(), CountBefore + 1));

				GEditor->UndoTransaction();
				FlushUntil([this, CountBefore]()
				{
					return Toolkit->QueryComponentsOnSelectedEntity().Num() == CountBefore;
				});

				TestFalse(TEXT("Subobject editor no longer shows the component after Undo"),
					Toolkit->QueryComponentsOnSelectedEntity().ContainsByPredicate([](const TWeakObjectPtr<verse::component>& C)
					{
						return C.IsValid() && C->IsA<verse::prefab_test_component>();
					}));
			});

			It("Redo after an undone add restores the component in the subobject editor", [this]()
			{
				REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/0));
				SelectAndFlush(PrefabRootArchetype);

				const int32 CountBefore = Toolkit->QueryComponentsOnSelectedEntity().Num();
				AddComponentFunc(PrefabRootArchetype, verse::prefab_test_component::StaticClass());

				FlushUntil([this, CountBefore]()
				{
					return Toolkit->QueryComponentsOnSelectedEntity().Num() != CountBefore;
				});
				REQUIRE(TestEqual(TEXT("Component visible after add"), Toolkit->QueryComponentsOnSelectedEntity().Num(), CountBefore + 1));

				GEditor->UndoTransaction();
				FlushUntil([this, CountBefore]()
				{
					return Toolkit->QueryComponentsOnSelectedEntity().Num() == CountBefore;
				});
				REQUIRE(TestEqual(TEXT("Component gone after Undo"), Toolkit->QueryComponentsOnSelectedEntity().Num(), CountBefore));

				GEditor->RedoTransaction();
				FlushUntil([this, CountBefore]()
				{
					return Toolkit->QueryComponentsOnSelectedEntity().Num() == CountBefore + 1;
				});

				TestTrue(TEXT("Component restored in subobject editor after Redo"),
					Toolkit->QueryComponentsOnSelectedEntity().ContainsByPredicate([](const TWeakObjectPtr<verse::component>& C)
					{
						return C.IsValid() && C->IsA<verse::prefab_test_component>();
					}));
			});

			It("Undo after removing a component restores it in the subobject editor", [this]()
			{
				REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/0));
				SelectAndFlush(PrefabRootArchetype);

				verse::component* Comp = AddComponentFunc(PrefabRootArchetype, verse::prefab_test_component::StaticClass());
				REQUIRE(TestNotNull(TEXT("Component created"), Comp));

				const int32 CountBeforeAdd = Toolkit->QueryComponentsOnSelectedEntity().Num();
				FlushUntil([this, CountBeforeAdd]()
				{
					return Toolkit->QueryComponentsOnSelectedEntity().Num() != CountBeforeAdd;
				});
				const int32 CountAfterAdd = Toolkit->QueryComponentsOnSelectedEntity().Num();
				REQUIRE(TestTrue(TEXT("Component visible after add"), CountAfterAdd > CountBeforeAdd));

				RemoveComponentFunc(PrefabRootArchetype, Comp);
				FlushUntil([this, CountAfterAdd]()
				{
					return Toolkit->QueryComponentsOnSelectedEntity().Num() != CountAfterAdd;
				});
				REQUIRE(TestEqual(TEXT("Component gone after remove"), Toolkit->QueryComponentsOnSelectedEntity().Num(), CountBeforeAdd));

				GEditor->UndoTransaction();
				FlushUntil([this, CountAfterAdd]()
				{
					return Toolkit->QueryComponentsOnSelectedEntity().Num() == CountAfterAdd;
				});

				TestTrue(TEXT("Component restored in subobject editor after Undo"),
					Toolkit->QueryComponentsOnSelectedEntity().ContainsByPredicate([](const TWeakObjectPtr<verse::component>& C)
					{
						return C.IsValid() && C->IsA<verse::prefab_test_component>();
					}));
			});

			It("Redo after an undone remove removes the component again", [this]()
			{
				REQUIRE(SetupEditorWithPrefab(/*NumChildren=*/0));
				SelectAndFlush(PrefabRootArchetype);

				verse::component* Comp = AddComponentFunc(PrefabRootArchetype, verse::prefab_test_component::StaticClass());
				REQUIRE(TestNotNull(TEXT("Component created"), Comp));

				const int32 CountBeforeAdd = Toolkit->QueryComponentsOnSelectedEntity().Num();
				FlushUntil([this, CountBeforeAdd]()
				{
					return Toolkit->QueryComponentsOnSelectedEntity().Num() != CountBeforeAdd;
				});
				const int32 CountAfterAdd = Toolkit->QueryComponentsOnSelectedEntity().Num();
				REQUIRE(TestTrue(TEXT("Component visible after add"), CountAfterAdd > CountBeforeAdd));

				RemoveComponentFunc(PrefabRootArchetype, Comp);
				FlushUntil([this, CountAfterAdd]()
				{
					return Toolkit->QueryComponentsOnSelectedEntity().Num() != CountAfterAdd;
				});
				REQUIRE(TestEqual(TEXT("Component gone after remove"), Toolkit->QueryComponentsOnSelectedEntity().Num(), CountBeforeAdd));

				GEditor->UndoTransaction();
				FlushUntil([this, CountAfterAdd]()
				{
					return Toolkit->QueryComponentsOnSelectedEntity().Num() == CountAfterAdd;
				});
				REQUIRE(TestEqual(TEXT("Component restored after Undo"), Toolkit->QueryComponentsOnSelectedEntity().Num(), CountAfterAdd));

				GEditor->RedoTransaction();
				FlushUntil([this, CountBeforeAdd]()
				{
					return Toolkit->QueryComponentsOnSelectedEntity().Num() == CountBeforeAdd;
				});

				TestFalse(TEXT("Component gone again in subobject editor after Redo"),
					Toolkit->QueryComponentsOnSelectedEntity().ContainsByPredicate([](const TWeakObjectPtr<verse::component>& C)
					{
						return C.IsValid() && C->IsA<verse::prefab_test_component>();
					}));
			});
		});

	}); // end Describe({"API","UI"}, ...)
}

} // namespace FEntityPrefabEditorSlateTests

#undef REQUIRE
#undef LOCTEXT_NAMESPACE

#endif // WITH_AUTOMATION_WORKER
