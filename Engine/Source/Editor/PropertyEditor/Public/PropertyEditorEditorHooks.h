// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Delegates/Delegate.h"
#include "Layout/Margin.h"
#include "Misc/Attribute.h"
#include "Misc/NotNull.h"
#include "UObject/TopLevelAssetPath.h"
#include "SelectedActorInfo.h"

class UObject;
class AActor;
class UBlueprint;
class UClass;
class UFunction;
class UStruct;
class UWorld;
class USelection;
class UFactory;
class FProperty;
class FTimerManager;
class FEditPropertyChain;
class UEditorMetadataOverrides;
class IPropertyHandle;
class SToolTip;
class SWidget;
class FAssetThumbnailPool;
struct FAssetData;
struct FSlateBrush;

/**
 * Plain config for the property-editor asset thumbnail widget. Mirrors the subset of
 * UnrealEd's FAssetThumbnailConfig that PropertyEditor actually sets, so the (UnrealEd-owned)
 * thumbnail type need not leak into this module.
 */
struct FPropertyEditorThumbnailConfig
{
	TAttribute<FMargin> BorderPadding;
	TAttribute<const FSlateBrush*> AssetBorderImageOverride;
	TOptional<FLinearColor> AssetTypeColorOverride;
};

/**
 * Opaque, stateful handle to an asset thumbnail. The concrete implementation lives in UnrealEd
 * and wraps FAssetThumbnail; PropertyEditor only ever holds it via TSharedPtr.
 */
class IPropertyEditorAssetThumbnail
{
public:
	virtual ~IPropertyEditorAssetThumbnail() = default;
	virtual TSharedRef<SWidget> MakeThumbnailWidget(const FPropertyEditorThumbnailConfig& Config) = 0;
	virtual const FAssetData& GetAssetData() const = 0;
	virtual void SetAsset(const FAssetData& InAssetData) = 0;
};

/**
 * Editor hooks that let PropertyEditor reach UnrealEd/EditorEngine functionality
 * without taking a module dependency on UnrealEd. UUnrealEdEngine binds these at
 * Init and unbinds them at PreExit; in non-editor configurations they stay unbound.
 */
struct FPropertyEditorHooks
{
	// asseteditor
	TDelegate<void(UObject*)> OpenEditorForAsset;
	TDelegate<void(UObject*)> OpenEditorForAssetWithFallback;
	TDelegate<void*(UObject*, FName)> FindPropertyEditorToolkitForAsset;

	// metadata — generic editor-subsystem accessor so the binder (UnrealEd) needn't name EditorConfig types (would cycle).
	// Callers pass the UEditorSubsystem-derived StaticClass() and Cast the result.
	TDelegate<UObject*(const UClass* /*EditorSubsystemClass*/)> GetEditorSubsystemByClass;

	// selection
	TDelegate<void(bool /*bNoteSelectionChange*/, bool /*bDeselectBSPSurfs*/)> SelectNone;
	TDelegate<void(AActor* /*Actor*/, bool /*bInSelected*/, bool /*bNotify*/, bool /*bSelectEvenIfHidden*/)> SelectActor;
	TDelegate<const UClass*(const UClass* /*RequiredParentClass*/)> GetFirstSelectedClass;
	TDelegate<USelection*()> GetSelectedActors;
	TDelegate<USelection*(const UClass* /*Class*/)> GetSelectedSet;
	TDelegate<USelection*()> GetSelectedObjects;
	// USelection::GetTop is inline and pulls out-of-line USelection::Num/GetSelectedObject (UnrealEd); resolve the top object editor-side.
	TDelegate<UObject*(const UClass* /*Class*/, const UClass* /*RequiredInterface*/)> GetTopSelectedActor;
	TDelegate<UObject*(const UClass* /*Class*/, const UClass* /*RequiredInterface*/)> GetTopSelectedObjectOfClass;
	TDelegate<UObject*(const UClass* /*Class*/)> GetTopSelectedObject;

	// viewport
	TDelegate<void(UObject*)> EditObject;
	TDelegate<void(const TArray<UObject*>&)> SyncBrowserToObjects;
	TDelegate<void(const TArray<FAssetData>&)> SyncBrowserToAssets;
	TDelegate<void(const TArray<AActor*>&, bool)> MoveViewportCamerasToActor;

	// assetfilter
	TDelegate<bool()> IsAssetReferenceFilterActive;
	TDelegate<bool(const FAssetData&, const TArray<FAssetData>&, const TSharedPtr<IPropertyHandle>&, FText&)> PassesAssetReferenceFilter;

	// coloration
	TDelegate<void(UWorld* /*InWorld*/, const FString& /*PropertyValue*/, FProperty* /*Property*/, UClass* /*CommonBaseClass*/, TSharedRef<FEditPropertyChain>* /*PropertyChain*/, bool /*bSelectActors*/)> SetPropertyColorationTarget;
	TDelegate<bool()> IsPropertyColorationModeActive;

	// pie
	TDelegate<UWorld*()> GetPIEWorld;
	TDelegate<UWorld*(UWorld*)> SetPlayInEditorWorld;
	TDelegate<void(UWorld*)> RestoreEditorWorld;

	// settings
	TDelegate<bool()> GetShowFriendlyNames;
	TDelegate<bool()> GetShowHiddenPropertiesWhilePlaying;
	TDelegate<bool()> GetEnableMiddleEllipsis;
	TDelegate<float()> GetAssetPickerSizeScale;
	TDelegate<int32()> GetPropertyMatrixPasteWarningThreshold;
	TDelegate<bool()> GetDisallowEditorUtilityBlueprintFunctionsInDetailsView;

	// timer
	TDelegate<class FTimerManager*()> GetEditorTimerManager;

	// editordelegates
	TDelegate<void()> LoadSelectedAssetsIfNeeded;
	TMulticastDelegate<void()> PostUndoRedo;
	FDelegateHandle PostUndoRedoForwardHandle;

	// classutils
	TDelegate<UClass*(const FString& /*ClassName*/)> GetClassFromString;
	TDelegate<TSharedRef<SToolTip>(const UClass* /*Class*/)> GetClassTooltip;

	// assetselection
	TDelegate<int32(UWorld* /*InWorld*/)> GetNumSelectedSurfaces;
	TDelegate<bool(UWorld* /*InWorld*/)> IsAnySurfaceSelected;
	TDelegate<FSelectedActorInfo(const TArray<AActor*>& /*SelectedActors*/)> BuildSelectedActorInfo;

	// fileutils
	TDelegate<bool(bool /*bPromptUserToSave*/, bool /*bSaveMapPackages*/, bool /*bSaveContentPackages*/)> SaveDirtyPackages;

	// kismet
	TDelegate<UBlueprint*(const FText& /*InWindowTitle*/, UClass* /*InParentClass*/, const FString& /*NewNameSuggestion*/)> CreateBlueprintFromClass;
	TDelegate<bool(const UBlueprint* /*Blueprint*/, const UClass* /*Class*/)> CanBlueprintImplementInterface;
	TDelegate<bool(const UClass* /*Class*/)> CanCreateBlueprintOfClass;

	// objecttools
	TDelegate<FText(const UFunction*)> GetUserFacingFunctionName;

	// getfriendlyname
	TDelegate<FString(const FProperty* /*Property*/, UStruct* /*OwnerStruct*/)> GetPropertyFriendlyName;

	// categoryutils
	TDelegate<bool(const UStruct*, const FString&)> IsCategoryHiddenFromClass;
	TDelegate<FString(const FString&)> GetCategoryDisplayString;

	// blueprinteditorutils
	TDelegate<bool(UBlueprint* /*Blueprint*/, FTopLevelAssetPath /*InterfaceClassPathName*/)> ImplementNewInterface;
	TDelegate<void(UObject* /*ModifiedObject*/, TArray<UObject*>& /*ArchetypeInstances*/)> HandleDisableEditableWhenInherited;
	TDelegate<bool(const UBlueprint* /*Blueprint*/)> IsEditorUtilityBlueprint;

	// transactions (split begin/end across callbacks; editor maps to GEditor->Begin/EndTransaction)
	TDelegate<void(const TCHAR* /*Context*/, const FText& /*Description*/, UObject* /*PrimaryObject*/)> BeginTransaction;
	TDelegate<void()> EndTransaction;

	// sourcecodenav
	TDelegate<bool(const UClass* /*InClass*/)> CanNavigateToClass;
	TDelegate<void(const UClass* /*InClass*/)> NavigateToClass;
	TDelegate<FText()> GetSelectedSourceCodeIDE;

	// propertyvisibility
	TDelegate<bool(const IPropertyHandle& /*PropertyHandle*/)> ShouldHidePropertyForDetailsPanel;
	TDelegate<bool(const FProperty* /*Property*/)> ShouldHideProperty;
	TDelegate<bool(TNotNull<const FProperty*> /*Property*/)> ConsiderPropertyForOverriddenState;

	// diffutils (AssetTools/UnrealEd helpers used by DiffUtils.cpp)
	TDelegate<void(UObject* /*OldAsset*/, UObject* /*NewAsset*/)> DiffAssets;
	TDelegate<TSet<FString>(const UStruct* /*Class*/)> GetHiddenCategories;

	// factory (UFactory lives in UnrealEd; invert member queries + asset creation so PropertyEditor needn't include Factories/Factory.h)
	TDelegate<UClass*(UFactory* /*Factory*/)> GetFactorySupportedClass;
	TDelegate<FText(UFactory* /*Factory*/)> GetFactoryDisplayName;
	TDelegate<FText(UFactory* /*Factory*/)> GetFactoryToolTip;
	TDelegate<void(UFactory* /*Factory*/, const TSharedPtr<IPropertyHandle>& /*PropertyHandle*/, TFunction<void(UObject*)> /*OnCreated*/)> CreateAssetWithFactory;

	// thumbnail
	TDelegate<TSharedPtr<FAssetThumbnailPool>()> GetSharedThumbnailPool;
	TDelegate<TSharedPtr<FAssetThumbnailPool>(int32 /*NumInPool*/)> CreateThumbnailPool;
	TDelegate<TSharedPtr<IPropertyEditorAssetThumbnail>(const FAssetData& /*Asset*/, int32 /*W*/, int32 /*H*/, const TSharedPtr<FAssetThumbnailPool>& /*Pool*/)> CreateAssetThumbnail;
};

PROPERTYEDITOR_API FPropertyEditorHooks& GetPropertyEditorHooks();
