// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/SCompoundWidget.h"
#include "Templates/SharedPointer.h"

class FNiagaraStatelessEmitterTemplateViewModel;
class SGridPanel;
class ITextLayoutMarshaller;

/////////////////////////////////////////////////////////////////////////////////////////////////////////////// 

template<typename> class SListView;
class SComboButton;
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

	struct FAvailableModuleEntry
	{
		TWeakObjectPtr<UClass> ModuleClass;
		FText DisplayName;
		int32 ExistingCount = 0;
	};

	void RefreshList();
	TSharedRef<class ITableRow> OnGenerateRow(TSharedPtr<FModuleEntry> Entry, const TSharedRef<class STableViewBase>& Owner);
	TSharedRef<SWidget> BuildAddModuleMenu();
	TSharedRef<class ITableRow> OnGenerateAvailableRow(TSharedPtr<FAvailableModuleEntry> Entry, const TSharedRef<class STableViewBase>& Owner);
	void OnAvailableModuleClicked(TSharedPtr<FAvailableModuleEntry> Entry);
	void OnAvailableSearchTextChanged(const FText& InText);
	void RefreshAvailableFiltered();
	FReply Remove(int32 Index);

	FReply OnRowDragDetected(const FGeometry& Geometry, const FPointerEvent& Event, int32 SourceIndex);
	TOptional<EItemDropZone> OnRowCanAcceptDrop(const FDragDropEvent& Event, EItemDropZone Zone, TSharedPtr<FModuleEntry> Target);
	FReply OnRowAcceptDrop(const FDragDropEvent& Event, EItemDropZone Zone, TSharedPtr<FModuleEntry> Target);

	TSharedPtr<FNiagaraStatelessEmitterTemplateViewModel> ViewModel;
	TArray<TSharedPtr<FModuleEntry>> Entries;
	TArray<TSharedPtr<FAvailableModuleEntry>> AvailableModules;
	TArray<TSharedPtr<FAvailableModuleEntry>> AvailableModulesFiltered;
	FString AvailableFilter;
	TSharedPtr<SListView<TSharedPtr<FModuleEntry>>> ListView;
	TSharedPtr<SListView<TSharedPtr<FAvailableModuleEntry>>> AvailableListView;
	TSharedPtr<SComboButton> AddModuleButton;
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

