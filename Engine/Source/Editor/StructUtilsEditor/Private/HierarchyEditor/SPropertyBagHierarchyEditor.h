// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "DataHierarchyViewModelBase.h"
#include "PropertyBagDetails.h"
#include "EdGraph/EdGraphSchema.h"
#include "HierarchyEditor/PropertyBagHierarchyViewModel.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Templates/SubclassOf.h"
#include "Widgets/SCompoundWidget.h"

class UPropertyBagSchema;
class UPropertyBagHierarchyViewModel;

/** A wrapper around the actual hierarchy editor. Owns the view model. */
class STRUCTUTILSEDITOR_API SPropertyBagHierarchyEditor : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SPropertyBagHierarchyEditor)
		{}
		SLATE_EVENT(FSimpleDelegate, OnCloseRequested)
	SLATE_END_ARGS()

	/**
	 * @param InArgs 
	 * @param InPropertyBagHandle For initialization purposes only as it is expected to get invalidated. Internally we store another handle that we generate. 
	 * @param InPropertyUtilities Required to refresh the details panel that originally spawned this hierarchy editor
	 */
	void Construct(const FArguments& InArgs, TSharedRef<IPropertyHandle> InPropertyBagHandle, TSharedRef<IPropertyUtilities> InPropertyUtilities);
	virtual ~SPropertyBagHierarchyEditor() override;
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
	
	/** Returns the property handle that we generated ourselves via property row generator. */
	TSharedPtr<IPropertyHandle> GetPropertyBagHandle() const;
	void NavigateToProperty(const FPropertyBagPropertyDesc& PropertyDesc, bool bAddIfNotFound = false);

private:
	TSharedRef<SWidget> OnGenerateRowContentWidget(TSharedRef<FHierarchyElementViewModel> ElementViewModel) const;
	void OnAssetEditorClosed(UObject* Object, IAssetEditorInstance* AssetEditorInstance) const;
	
private:
	TWeakObjectPtr<const UPropertyBagSchema> PropertyBagSchemaCDO;
	TStrongObjectPtr<UPropertyBagHierarchyViewModel> HierarchyViewModel;
	
	TWeakObjectPtr<UHierarchyRoot> HierarchyRoot;
	
	TArray<TWeakObjectPtr<UObject>> OuterObjects;
	
	/** We recalculate this on tick. When differences are detected, we refresh the hierarchy editor. */
	uint64 LastPropertyBagHash = 0;
	
	FSimpleDelegate OnCloseRequested;
};
