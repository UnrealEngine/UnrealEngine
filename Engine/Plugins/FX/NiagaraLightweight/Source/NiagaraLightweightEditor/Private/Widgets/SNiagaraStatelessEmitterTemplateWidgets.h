// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Widgets/SCompoundWidget.h"
#include "Templates/SharedPointer.h"

class FNiagaraStatelessEmitterTemplateViewModel;
class SGridPanel;
class ITextLayoutMarshaller;

/////////////////////////////////////////////////////////////////////////////////////////////////////////////// 

template<typename> class SListView;
template<typename> class STreeView;
class FDragDropOperation;
enum class ECheckBoxState : uint8;
enum class EItemDropZone;

class SNiagaraStatelessEmitterTemplateModules : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNiagaraStatelessEmitterTemplateModules) {}
		SLATE_ARGUMENT(TSharedPtr<FNiagaraStatelessEmitterTemplateViewModel>, ViewModel)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SNiagaraStatelessEmitterTemplateModules() override;

	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;

private:
	struct FModuleEntry
	{
		int32 Index = INDEX_NONE;
		TWeakObjectPtr<UClass> ModuleClass;
	};

	struct FPaletteEntry
	{
		TWeakObjectPtr<UClass>				ModuleClass;
		FText								DisplayName;
		FText								ToolTip;
		int32								ActiveCount = 0;
		bool								bIsCategory = false;
		TArray<TSharedPtr<FPaletteEntry>>	Children;			// Categories only: every module in the category.
		TArray<TSharedPtr<FPaletteEntry>>	FilteredChildren;	// Categories only: the modules surviving the search filter.
	};

	void RefreshList();
	TSharedRef<class ITableRow> OnGenerateRow(TSharedPtr<FModuleEntry> Entry, const TSharedRef<class STableViewBase>& Owner);
	FText GetActiveModuleCountText() const;
	FReply Remove(int32 Index);

	void BuildPalette();
	void RefreshPaletteActiveCounts();
	void RefreshPaletteFiltered();
	TSharedRef<class ITableRow> OnGeneratePaletteRow(TSharedPtr<FPaletteEntry> Entry, const TSharedRef<class STableViewBase>& Owner);
	void OnGetPaletteChildren(TSharedPtr<FPaletteEntry> Entry, TArray<TSharedPtr<FPaletteEntry>>& OutChildren);
	void OnPaletteSearchTextChanged(const FText& InText);
	ECheckBoxState IsPaletteCategorized() const;
	void OnPaletteCategorizedChanged(ECheckBoxState NewState);
	FReply OnPaletteAddClicked(TSharedPtr<FPaletteEntry> Entry);
	void OnPaletteRowDoubleClicked(TSharedPtr<FPaletteEntry> Entry);
	FReply OnPaletteRowDragDetected(const FGeometry& Geometry, const FPointerEvent& Event, TSharedPtr<FPaletteEntry> Entry);

	FReply OnRowDragDetected(const FGeometry& Geometry, const FPointerEvent& Event, int32 SourceIndex);
	TOptional<EItemDropZone> OnRowCanAcceptDrop(const FDragDropEvent& Event, EItemDropZone Zone, TSharedPtr<FModuleEntry> Target);
	FReply OnRowAcceptDrop(const FDragDropEvent& Event, EItemDropZone Zone, TSharedPtr<FModuleEntry> Target);

	EVisibility GetEmptyListHintVisibility() const;
	bool IsPointerBelowLastRow(const FVector2f& AbsolutePosition) const;
	bool OnPanelAllowDrop(TSharedPtr<FDragDropOperation> Operation) const;
	FReply OnPanelDrop(const FGeometry& Geometry, const FDragDropEvent& Event);

	TSharedPtr<FNiagaraStatelessEmitterTemplateViewModel> ViewModel;
	TArray<TSharedPtr<FModuleEntry>> Entries;
	TArray<TSharedPtr<FPaletteEntry>> PaletteModules;		// Every module, alphabetical; owns the module entries.
	TArray<TSharedPtr<FPaletteEntry>> PaletteCategories;	// Every category, alphabetical; owns nothing but the grouping.
	TArray<TSharedPtr<FPaletteEntry>> PaletteRoots;			// What the tree displays, post filter and grouping mode.
	FString PaletteFilter;
	bool bPaletteCategorized = true;
	TSharedPtr<SListView<TSharedPtr<FModuleEntry>>> ListView;
	TSharedPtr<STreeView<TSharedPtr<FPaletteEntry>>> PaletteTreeView;
	FDelegateHandle TemplateChangedHandle;
};

/////////////////////////////////////////////////////////////////////////////////////////////////////////////// 

class UNiagaraStatelessEmitterTemplateAsset;

class SNiagaraStatelessEmitterTemplateFeatures : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNiagaraStatelessEmitterTemplateFeatures) {}
		SLATE_ARGUMENT(TSharedPtr<FNiagaraStatelessEmitterTemplateViewModel>, ViewModel)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SNiagaraStatelessEmitterTemplateFeatures() override;

	void OnRebuildWidget();

private:
	TSharedPtr<FNiagaraStatelessEmitterTemplateViewModel>	ViewModel;
	TSharedPtr<SGridPanel>									GridPanel;
	TWeakObjectPtr<UNiagaraStatelessEmitterTemplateAsset>	WeakAsset;
	FDelegateHandle											TemplateChangedHandle;
	FDelegateHandle											CompileCompleteHandle;
};

/////////////////////////////////////////////////////////////////////////////////////////////////////////////// 

class SNiagaraStatelessEmitterTemplateOutputVariables : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNiagaraStatelessEmitterTemplateOutputVariables) {}
		SLATE_ARGUMENT(TSharedPtr<FNiagaraStatelessEmitterTemplateViewModel>, ViewModel)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SNiagaraStatelessEmitterTemplateOutputVariables() override;

	void OnRebuildWidget();

private:
	TSharedPtr<FNiagaraStatelessEmitterTemplateViewModel>	ViewModel;
	TSharedPtr<SGridPanel>									GridPanel;
	FDelegateHandle											TemplateChangedHandle;
};

/////////////////////////////////////////////////////////////////////////////////////////////////////////////// 

class SNiagaraStatelessEmitterTemplateCodeView : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNiagaraStatelessEmitterTemplateCodeView) {}
		SLATE_ARGUMENT(TSharedPtr<FNiagaraStatelessEmitterTemplateViewModel>, ViewModel)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SNiagaraStatelessEmitterTemplateCodeView() override;

	void OnRebuildWidget();

	FText GetHlslText() const;

	void OnCopyToClipboard();

private:
	TSharedPtr<FNiagaraStatelessEmitterTemplateViewModel>	ViewModel;
	TSharedPtr<ITextLayoutMarshaller>						SyntaxHighlighter;
	FString													HlslAsString;
	FText													HlslAsText;
	FDelegateHandle											TemplateChangedHandle;
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////

struct FComputeKernelCompileMessage;
template<typename> class SListView;

class SNiagaraStatelessEmitterTemplateCompilationResults : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNiagaraStatelessEmitterTemplateCompilationResults) {}
		SLATE_ARGUMENT(TSharedPtr<FNiagaraStatelessEmitterTemplateViewModel>, ViewModel)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SNiagaraStatelessEmitterTemplateCompilationResults() override;

private:
	void RefreshMessages();
	TSharedRef<class ITableRow> OnGenerateRow(TSharedPtr<FComputeKernelCompileMessage> Item, const TSharedRef<class STableViewBase>& OwnerTable);
	FText GetStatusText() const;

	TSharedPtr<FNiagaraStatelessEmitterTemplateViewModel>	ViewModel;
	TArray<TSharedPtr<FComputeKernelCompileMessage>>		Messages;
	TSharedPtr<SListView<TSharedPtr<FComputeKernelCompileMessage>>> ListView;
	FDelegateHandle											CompilationCompleteHandle;
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////

class SNiagaraStatelessEmitterTemplateShaderMetrics : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNiagaraStatelessEmitterTemplateShaderMetrics) {}
		SLATE_ARGUMENT(TSharedPtr<FNiagaraStatelessEmitterTemplateViewModel>, ViewModel)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SNiagaraStatelessEmitterTemplateShaderMetrics() override;

private:
	void Rebuild();

	TSharedPtr<FNiagaraStatelessEmitterTemplateViewModel>	ViewModel;
	TSharedPtr<SGridPanel>									GridPanel;
	TWeakObjectPtr<UNiagaraStatelessEmitterTemplateAsset>	WeakAsset;
	FDelegateHandle											TemplateChangedHandle;
	FDelegateHandle											CompileCompleteHandle;
};

