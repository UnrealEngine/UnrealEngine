// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "CoreMinimal.h"
#include "DynamicWindMassDebugEditMode.h"
#include "Templates/SharedPointer.h"
#include "Types/SlateEnums.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class FAssetEditorToolkit;
class ISkeletalMeshEditor;
class IPersonaPreviewScene;
class SVerticalBox;
template <typename ItemType> class SComboBox;

class SDynamicWindMassViewerPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SDynamicWindMassViewerPanel) {}
		SLATE_ARGUMENT(TWeakPtr<class FAssetEditorToolkit>, InHostingApp)
	SLATE_END_ARGS()

	virtual ~SDynamicWindMassViewerPanel() override;

	void Construct(const FArguments& InArgs);

	static FName TabId();
	static void CloseAllTabs();

private:
	ISkeletalMeshEditor* GetSkeletalMeshEditor() const;

	TSharedPtr<IPersonaPreviewScene> GetPreviewScene() const;

	void RebuildValues();

	void OnSelectedBonesChanged(const TArray<FName>& InBoneNames, ESelectInfo::Type InSelectInfo);

	void InvalidatePreview();

	void AddValueRow(const FText& Label, const FText& Value);

	FReply OnCopyValuesClicked();

	void OnFieldSelectionChanged(TSharedPtr<EDynamicWindMassViewerField> NewField, ESelectInfo::Type SelectInfo);
	FText GetFieldComboText() const;

	TWeakPtr<FAssetEditorToolkit> HostingApp;

	static TArray<TWeakPtr<SDynamicWindMassViewerPanel>> LivePanels;

	TSharedPtr<FDynamicWindMassViewerState> ViewerState;

	TSharedPtr<SVerticalBox> ValueContainer;

	FString ValueClipboardText;
	TArray<TSharedPtr<EDynamicWindMassViewerField>> FieldOptions;
	TSharedPtr<SComboBox<TSharedPtr<EDynamicWindMassViewerField>>> FieldCombo;
};
