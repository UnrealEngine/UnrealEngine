// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IStructureDetailsView.h"
#include "Templates/SharedPointer.h"
#include "UObject/StructOnScope.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Widgets/SCompoundWidget.h"

class SChaosVDMainTab;
class IStructureDetailsView;
class FSubobjectEditorTreeNode;
class AActor;
class FPropertyPath;
struct FPointerEvent;
class SBox;
class SSplitter;
class IDetailsView;
class SSubobjectEditor;
class UObject;

/**
 * Simple details for CVD objects and structures
 */
class SChaosVDDetailsView : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SChaosVDDetailsView)
		{
		}
	SLATE_END_ARGS()

	virtual ~SChaosVDDetailsView() override;

	/** Constructs this widget with InArgs */
	void Construct(const FArguments& InArgs, const TSharedRef<SChaosVDMainTab>& InMainTab);

	/** Updates the current object this view details is viewing */
	CHAOSVD_API void SetSelectedObject(UObject* NewObject);

	/** Updates the current object this view details is viewing */
	template<typename TStruct>
	void SetSelectedStruct(TStruct* NewStruct);

	CHAOSVD_API void SetSelectedStruct(const TSharedPtr<FStructOnScope>& NewStruct);

	/** The details view showing the current selection: the struct view when a struct is selected, the object view otherwise. */
	IDetailsView* GetActiveDetailsView() const;

	/** Highlights a row of the active details view and scrolls it into view. The highlight stays until the next mouse
	 * click anywhere in the editor, or until ClearPropertyHighlight. */
	void HighlightPropertyUntilClick(const FPropertyPath& PropertyPath, bool bExpand);

	void ClearPropertyHighlight();

protected:

	TSharedPtr<IDetailsView> CreateObjectDetailsView();
	TSharedPtr<IStructureDetailsView> CreateStructureDataDetailsView() const;

	EVisibility GetStructDetailsVisibility() const;
	EVisibility GetObjectDetailsVisibility() const;

	void HandleMouseButtonDown(const FPointerEvent& MouseEvent);

	/** Set while a highlight waits for the click that dismisses it. */
	FDelegateHandle HighlightDismissHandle;

	TWeakObjectPtr<UObject> CurrentObjectInView;

	TWeakPtr<FStructOnScope> CurrentStructInView;
	
	TSharedPtr<IDetailsView> DetailsView;

	TSharedPtr<IStructureDetailsView> StructDetailsView;

	TWeakPtr<SChaosVDMainTab> MainTabWeakPtr;
};

template <typename TStruct>
void SChaosVDDetailsView::SetSelectedStruct(TStruct* NewStruct)
{
	TSharedPtr<FStructOnScope> StructDataView = nullptr;

	if (NewStruct)
	{
		StructDataView = MakeShared<FStructOnScope>(TStruct::StaticStruct(), reinterpret_cast<uint8*>(NewStruct));
	}

	SetSelectedStruct(StructDataView);
}
