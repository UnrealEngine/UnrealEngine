// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if !WITH_RIGVMLEGACYEDITOR
#include "Editor/RigVMEditor.h"

class RIGVMEDITOR_API SRigVMDetailsInspector : public SCompoundWidget, public FGCObject
{
	SLATE_BEGIN_ARGS( SRigVMDetailsInspector )
		: _ShowPublicViewControl(false)
		, _HideNameArea(true)
		, _SetNotifyHook(true)
		, _ShowTitleArea(false)
		, _ShowLocalVariables(false)
		, _ScrollbarAlignment(HAlign_Right)
		, _ShowSectionSelector(false)
	{}

	SLATE_ARGUMENT(TWeakPtr<FRigVMEditorBase>, Editor)
	SLATE_ARGUMENT(TWeakPtr<SRigVMEditorGraphExplorer>, GraphExplorer)
	SLATE_ATTRIBUTE( bool, ShowPublicViewControl )
	SLATE_ARGUMENT( bool, HideNameArea )
	SLATE_ARGUMENT( FIsPropertyEditingEnabled, IsPropertyEditingEnabledDelegate )
	SLATE_ARGUMENT( FOnFinishedChangingProperties::FDelegate, OnFinishedChangingProperties )
	SLATE_ARGUMENT( FName, ViewIdentifier)
	SLATE_ARGUMENT( bool, SetNotifyHook)
	SLATE_ARGUMENT( bool, ShowTitleArea)
	SLATE_ARGUMENT( bool, ShowLocalVariables)
	SLATE_ARGUMENT( TSharedPtr<SScrollBar>, ExternalScrollbar)
	SLATE_ARGUMENT( EHorizontalAlignment, ScrollbarAlignment)
	SLATE_ARGUMENT( bool, ShowSectionSelector)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs){}

	/** Options for ShowDetails */
	struct FShowDetailsOptions
	{
		FText ForcedTitle;
		bool bForceRefresh;

		FShowDetailsOptions()
			:ForcedTitle()
			,bForceRefresh(false)
		{}
		
		FShowDetailsOptions(const FText& InForcedTitle, bool bInForceRefresh = false)
			:ForcedTitle(InForcedTitle)
			,bForceRefresh(bInForceRefresh)
		{}
	};


 	/** Update the inspector window to show information on the supplied object */
	void ShowDetailsForSingleObject(UObject* Object, const FShowDetailsOptions& Options = FShowDetailsOptions()){}

 	/** Update the inspector window to show information on the supplied objects */
	void ShowDetailsForObjects(const TArray<UObject*>& PropertyObjects, const FShowDetailsOptions& Options = FShowDetailsOptions()){}

 	/** Update the inspector window to show single struct. This invalidates ShowDetailsForObjects */
	void ShowSingleStruct(TSharedPtr<FStructOnScope> InStructToDisplay){}

	TSharedPtr<class IDetailsView> GetPropertyView() const { return PropertyView; }

	void SetOwnerTab(TSharedRef<SDockTab> Tab);
	TSharedPtr<SDockTab> GetOwnerTab() const { return OwnerTab.Pin(); }

	/** returns the list of selected objects */
	const TArray< TWeakObjectPtr<UObject> >& GetSelectedObjects() const { return SelectedObjects; }

	virtual void AddReferencedObjects(FReferenceCollector& Collector) override { Collector.AddReferencedObjects(RefreshPropertyObjects); }
	virtual FString GetReferencerName() const override { return TEXT("SRigVMDetailsInspector"); }

protected:

	/** The tab that owns this details view. */
	TWeakPtr<SDockTab> OwnerTab;

	/** Property viewing widget */
	TSharedPtr<class IDetailsView> PropertyView;

	/** Selected objects for this detail view */
	TArray< TWeakObjectPtr<UObject> > SelectedObjects;

	/** Holds the property objects that need to be displayed by the inspector starting on the next tick */
	TArray<TObjectPtr<UObject>> RefreshPropertyObjects;
};
#endif