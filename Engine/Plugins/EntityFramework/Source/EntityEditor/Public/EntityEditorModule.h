// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma  once

#include "SubobjectDataAdapterBase.h"
#include "Containers/Set.h"
#include "DataStorage/Handles.h" // UE::Editor::DataStorage::RowHandle
#include "Delegates/IDelegateInstance.h"
#include "Modules/ModuleInterface.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "UnrealEdMisc.h" // EMapChangeType

extern ENTITYEDITOR_API int32 GbEnableAssetComponentSupport;

class FVerseClassComboEntry;
class FLevelEditorViewportClient;
class FPlacementModeID;
class FEntityContextMenu;
class FEntitySubobjectContextMenu;
typedef TSharedPtr<class FVerseClassComboEntry> FVerseClassComboEntryPtr;
class FPropertyStateChangeMonitor;
class FAssetComponentHelpers;
class IVerseInstanceMessagePathProvider;
class AActor;
class IAdvancedRenamerProvider;
class IPropertyTypeIdentifier;
struct FOnGenerateGlobalRowExtensionArgs;
struct FPropertyRowExtensionButton;
struct FVerseEditorProjectInfo;
class IConsoleVariable;

namespace UE::Toolset
{
	class FToolsetRegistration;
}

namespace UE::EntityEditor
{
	class FEntitySpreadsheetMenu;
}

/**
* The public interface to this module
*/
class FEntityEditorModule : public IModuleInterface
{
public:
	// Begin IModuleInterface
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	virtual void PreUnloadCallback() override;

	FPropertyStateChangeMonitor& GetPropertyStateChangeWatcher() const { return *PropertyStateChangeWatcher; }

	FAssetComponentHelpers& GetAssetComponentHelpers() const { return *AssetComponentHelpers.Get(); }

	// TODO: This is a temporary solution for hiding epic_internal classes. These functions should not be needed once the editor fully respects Verse access specifiers
	using FOnShouldFilterEpicInternalClasses = TDelegate<bool()>;

	void SetEpicInternalClassFilter(FOnShouldFilterEpicInternalClasses InFilter) { EpicInternalClassFilter = MoveTemp(InFilter); }
	void SetEpicInternalConstructorClassFilter(FOnShouldFilterEpicInternalClasses InFilter) { EpicInternalConstructorClassFilter = MoveTemp(InFilter); }

	/** Returns whether epic_internal classes should be filtered from entity/prefab pickers. Defaults to true (filter ON) when no delegate is bound. */
	bool ShouldFilterEpicInternalClasses() const { return !EpicInternalClassFilter.IsBound() || EpicInternalClassFilter.Execute(); }

	/** Returns whether epic_internal constructor classes should be filtered from entity/prefab pickers. Defaults to true (filter ON) when no delegate is bound. */
	bool ShouldFilterEpicInternalConstructorClasses() const { return !EpicInternalConstructorClassFilter.IsBound() || EpicInternalConstructorClassFilter.Execute(); }

	struct FPickerExemptHandle
	{
		static FPickerExemptHandle CreateHandle();
		bool IsValid() const { return Id != 0; }
		void Reset() { Id = 0; }
		bool operator==(const FPickerExemptHandle& Other) const { return Id == Other.Id; }

	private:
		friend class FEntityEditorModule;
		uint64 Id = 0;
		static uint64 NextPickerExemptId;
	};

	ENTITYEDITOR_API FPickerExemptHandle AddPickerExemptBaseClass(const UClass* InBaseClass);
	ENTITYEDITOR_API void RemovePickerExemptBaseClass(FPickerExemptHandle& Handle);
	ENTITYEDITOR_API bool IsClassExemptFromInternalFilters(const UClass* InClass) const;

	// Publishes the level's entry as the base of the FEditingVerseScopeStack on the level editor's root scope row.
	// Called on map change, and again after the level entity is replaced, since the root is its row.
	void RefreshLevelEditorScopeRoot(UWorld* World);

private:

	~FEntityEditorModule() override;
	
	void PlugIntoPlacementMode();
	void PlugIntoTypedElementSelection();
	void PlugIntoPropertyMatrix();

	void RegisterPlaceableItems(const FName& CategoryID);

	void OnPostEngineInit();
	void OnEnginePreExit();

	void OnPreForceDeleteObjects(const TArray<UObject*>& Objects);

	void NotifyEntityExportFailure(FText InExportOperationName);

	void OnAdvancedRenamerOpen(TArray<TWeakObjectPtr<AActor>>& Actors);
	void AddEntityRenameProvider(TArray<TSharedRef<IAdvancedRenamerProvider>>& OutProviders);
	void CanOpenEntityRenameProvider(bool& bOutCanOpen);
	void RegisterSelectedObjectsBatchRenameContextMenuEntry();

	// Register/unregister the legacy verse::entity and ?verse::entity (optional) reference customizations. Kept in sync with
	// the TEDS.UI.PropertyEditorOverride cvar so the legacy path is active only when the TEDS UI override is disabled.
	void SetEntityReferenceCustomizationsEnabled(bool bEnabled);
	void OnTedsUiOverrideChanged(IConsoleVariable* CVar);

	// Keeps USceneGraphEditorSubsystem's tools registered with the AI toolset registry while SceneGraphEditorSubsystem.EnableToolset is on.
	void SetSceneGraphToolsetEnabled(bool bEnabled);
	void OnSceneGraphToolsetEnabledChanged(IConsoleVariable* Variable);

	// Keeps FVerseAccessSpecifierEnforcementColumn on the TEDS root scope in sync with its inputs
	void PublishAccessSpecifierEnforcement();
	void OnEnforceAccessSpecifierCVarChanged(IConsoleVariable* CVar);
	void OnCurrentVerseProjectChanged(const FVerseEditorProjectInfo& ProjectInfo);

	void ClearLevelEditorScopeRoot();
	void SetLevelEditorScopeRoot(UE::Editor::DataStorage::RowHandle RootEntityRow);
	void OnLevelEditorMapChanged(UWorld* World, EMapChangeType ChangeType);

	void RegisterGizmoCustomization();

	FDelegateHandle EditorInitializedHandle;
	FDelegateHandle LevelEditorCreatedHandle;
	FDelegateHandle PlacementCategoryRefreshHandle;
	FDelegateHandle EntityListUpdatedHandle;
	FDelegateHandle DropOntoContentBrowserHandle;
	FDelegateHandle ForceDeleteObjectsHandle;
	FDelegateHandle ObjectsReplacedHandle;
	FDelegateHandle TedsUiOverrideChangedHandle;
	FDelegateHandle SceneGraphToolsetEnabledChangedHandle;
	FDelegateHandle EnforceAccessSpecifierCVarChangedHandle;
	FDelegateHandle CurrentVerseProjectChangedHandle;
	FDelegateHandle LevelEditorMapChangedHandle;
	FDelegateHandle LevelViewportClientListChangedHandle;

	TSet<FLevelEditorViewportClient*> ViewportClientsWithGizmoCustomization;

	void HandleDetailsPanelRowExtension(
		const FOnGenerateGlobalRowExtensionArgs& InArgs,
		TArray<FPropertyRowExtensionButton>& OutExtensions);

	TArray<FVerseClassComboEntryPtr>* VerseClassList = nullptr;
	TArray<TOptional<FPlacementModeID>> EntityCategoryItemIDs;

	TUniquePtr<FEntityContextMenu> EntityContextMenu;
	TUniquePtr<FEntitySubobjectContextMenu> EntitySubobjectContextMenu;
	TUniquePtr<UE::EntityEditor::FEntitySpreadsheetMenu> EntitySpreadsheetMenu;
	TUniquePtr<FPropertyStateChangeMonitor> PropertyStateChangeWatcher;
	TUniquePtr<UE::Toolset::FToolsetRegistration> SceneGraphToolsetRegistration;
	TSharedPtr<FAssetComponentHelpers> AssetComponentHelpers;

	TSharedPtr<IVerseInstanceMessagePathProvider> VerseInstancePathProvider;

	TArray<FName> CustomizedProperties;

	// Identifies optionals of verse::entity for the legacy optional entity customization. Needed to unregister it.
	TSharedPtr<IPropertyTypeIdentifier> OptionalEntityIdentifier;
	TArray<FName> CustomizedClasses;
	TArray<FName> SuppressedDevelopmentStatusClasses;

	FOnShouldFilterEpicInternalClasses EpicInternalClassFilter;
	FOnShouldFilterEpicInternalClasses EpicInternalConstructorClassFilter;

	TMap<uint64, TWeakObjectPtr<const UClass>> PickerExemptBaseClasses;

	FSubobjectDataAdapterHandle SubobjectDataAdapterHandle;
	FSubobjectDataSubsystemAdapterHandle SubobjectDataSubsystemAdapterHandle;
	
};
