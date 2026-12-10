// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SInterchangeImportDialogWithPreset.h"

#include "InterchangeImportDialogStyle.h"
#include "InterchangeImportDialogSettingsCache.h"
#include "InterchangeImportDialogUtils.h"
#include "InterchangeImportDialogWithPreset.h"
#include "SInterchangeImportDialogCommonSection.h"
#include "SInterchangeImportDialogConflictSection.h"
#include "SInterchangeImportDialogPresetSection.h"
#include "SInterchangeImportDialogPreviewSection.h"
#include "SInterchangeImportDialogTranslatorSection.h"

#include "InterchangeImportPresetAsset.h"
#include "InterchangeManager.h"
#include "InterchangeTranslatorBase.h"
#include "Tasks/InterchangeTaskPipeline.h"
#include "Tasks/InterchangeTaskTranslator.h"

#include "Async/Async.h"
#include "Async/UniqueLock.h"
#include "Editor.h"
#include "Dialogs/Dialogs.h"
#include "Editor/Transactor.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "HAL/Event.h"
#include "IDocumentation.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/MessageDialog.h"
#include "Misc/ScopedSlowTask.h"
#include "Misc/ScopeLock.h"
#include "SPrimaryButton.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "Styling/AppStyle.h"
#include "UObject/UObjectHash.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::Interchange::ImportDialog
{
	ENUM_CLASS_FLAGS(SInterchangeImportDialogWithPreset::EExecutionStatus)

	namespace
	{
		static_assert(sizeof(EImportStatus) == sizeof(uint8), "EImportStatus must fit in the low byte of ImportStatus");
		// Width of the status field
		constexpr uint32 ImportStatusBitCount = 8;
		constexpr uint32 ImportStatusMask = (1u << ImportStatusBitCount) - 1; //0x100 -1 = 0xFF = 0b1111'1111

		/**
		 * Takes the current DWORD and the new status
		 * Returns the next DWORD: increment the counter, with the new status in the low byte
		 * e.g: New Status                           -> EImportStatus::ReadyToTranslate (2)
		 *      Previous Change                      -> counter = 3 ; status = EImportStatus::Transforming (5)    0x0000'0305
		 *      Shift by status bit count            -> Drops old status                                          0x0000'0003
		 *      Increment:                           -> counter = 4                                               0x0000'0004
		 *      counter shifted back to its position -> low byte = 00                                             0x0000'0400
		 *      new status added (| op)              -> counter = 4, status = EImportStatus::ReadyToTranslate (2) 0x0000'0402
		 */
		constexpr uint32 MakeImportStatusChange(uint32 PreviousChange, EImportStatus NewImportStatus)
		{
			// Wraps after 2^24 changes, far more than can happen between two wake-ups of the task, so we're safe
			const uint32 ChangeCount = (PreviousChange >> ImportStatusBitCount) + 1;
			return (ChangeCount << ImportStatusBitCount) | static_cast<uint8>(NewImportStatus);
		}

		/**
		 * Returns the Import Status without the counter after a change
		 * e.g: Change = 0402 -> EImportStatus::ReadyToTranslate (2)
		 */
		constexpr EImportStatus GetImportStatusFromChange(uint32 Change)
		{
			return static_cast<EImportStatus>(Change & ImportStatusMask);
		}

		/**
		 * Gives up the last reference to a pinned dialog on the game thread.
		 *
		 * The tasks below pin the dialog so it stays alive while they run, which means a task that outlives
		 * the dialog ends up as its last owner. A Slate widget, and the details views and UObject handles
		 * this one holds, must not be destroyed from a worker thread.
		 */
		void ReleaseDialogOnGameThread(FImportDialogWithPresetPtr&& DialogPtr)
		{
			if (DialogPtr.IsValid() && !IsInGameThread())
			{
				AsyncTask(ENamedThreads::GameThread, [Pinned = MoveTemp(DialogPtr)]() mutable
				{
					Pinned.Reset();
				});
			}
		}
	}

	SInterchangeImportDialogWithPreset::~SInterchangeImportDialogWithPreset()
	{
		if (TSharedPtr<SWindow> OwnerWindow = OwnerWindowWeakPtr.Pin())
		{
			OwnerWindow->GetOnWindowClosedEvent().RemoveAll(this);
		}
	}

	void SInterchangeImportDialogWithPreset::Construct(const FArguments& InArgs)
	{
		LLM_SCOPE_BYNAME(TEXT("Interchange"));

		TSharedPtr<SWindow, ESPMode::ThreadSafe> OwnerWindow = InArgs._OwnerWindow.Pin();
		if (!OwnerWindow.IsValid())
		{
			return;
		}

		FImportAsyncHelperPtr AsyncHelper = InArgs._AsyncHelper.Pin();
		if (!AsyncHelper.IsValid() || !AsyncHelper->HasValidSourceState() || AsyncHelper->SourceDatas.IsEmpty())
		{
			return;
		}

		if (AsyncHelper->Translators.IsEmpty() || AsyncHelper->Translators[0] == nullptr)
		{
			return;
		}

		OwnerWindowWeakPtr = OwnerWindow;
		AsyncHelperWeakPtr = AsyncHelper;

		OwnerWindow->GetOnWindowClosedEvent().AddRaw(this, &SInterchangeImportDialogWithPreset::OnWindowClosed);

		SourceData = AsyncHelper->SourceDatas[0];
		CachedContainer = TStrongObjectPtr<UInterchangeBaseNodeContainer>(NewObject<UInterchangeBaseNodeContainer>(GetTransientPackage(), NAME_None));
		PipelineContainer = TStrongObjectPtr<UInterchangeImportDialogPipelines>(NewObject<UInterchangeImportDialogPipelines>(GetTransientPackage(), NAME_None));

		PipelineContainer->Pipelines = AsyncHelper->Pipelines;

		FImportDialogWithPresetWeak ThisWeakPtr(StaticCastWeakPtr<SInterchangeImportDialogWithPreset>(AsWeak()));

		// Must create SInterchangeImportDialogPresetSection because it sets the initial PresetAsset
		// in SInterchangeImportDialogPresetSection::Construct
		PresetSection = SNew(SInterchangeImportDialogPresetSection, ThisWeakPtr, nullptr)
			.Translator(AsyncHelper->Translators[0].Get())
			.ImportType(AsyncHelper->TaskData.ImportType);

		constexpr float PaddingBottom = 5.f;
		constexpr float LabelRowPaddingLeft = 10.f;

		this->ChildSlot
		[
			SNew(SBorder)
			.Padding(FMargin(0.f, 10.f, 10.f, 10.f))
			.BorderImage(FAppStyle::GetBrush("Brushes.Panel"))
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				.HAlign(HAlign_Left)
				.Padding(LabelRowPaddingLeft, 0.f, 0.f, PaddingBottom)
				[
					GetHeaderSection()
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.f, 0.f, 0.f, PaddingBottom)
				[
					SNew(SSeparator)
					.Orientation(Orient_Horizontal)
					.Thickness(1.f)
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(LabelRowPaddingLeft, 0.f, 0.f, PaddingBottom)
				[
					PresetSection.ToSharedRef()
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(LabelRowPaddingLeft, 0.f, 0.f, PaddingBottom)
				[
					GetSearchSection()
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.f, 0.f, 0.f, PaddingBottom)
				[
					SNew(SSeparator)
					.Orientation(Orient_Horizontal)
					.Thickness(1.f)
				]
				+ SVerticalBox::Slot()
				.FillHeight(1.f)
				.Padding(0.f, 0.f, 0.f, PaddingBottom)
				[
					GetTuningSection()
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.VAlign(VAlign_Bottom)
				.Padding(0.f, 0.f, 0.f, PaddingBottom)
				[
					GetFooterSection()
				]
			]
		];
	}

	TSharedRef<SWidget> SInterchangeImportDialogWithPreset::GetHeaderSection()
	{
		return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(0.f, 0.f, Layout::LabelPadding, 0.f)
		[
			// Reserve the shared label column width so the path below/above lines up with the preset dropdown.
			SNew(SBox)
			.MinDesiredWidth(Layout::LabelColumnWidth)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Font(FInterchangeImportDialogStyle::Get().GetFontStyle("FontStyle.NormalFont"))
				.Text(NSLOCTEXT("InterchangePipelineImportDialog", "SInterchangePipelineImportDialog_SourceLabel", "Import Source"))
			]
		]
		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		.VAlign(VAlign_Center)
		.Padding(0.f, 0.f, 0.f, 0.f)
		[
			SNew(STextBlock)
			.Font(FInterchangeImportDialogStyle::Get().GetFontStyle("FontStyle.NormalFont"))
			.Text(FText::FromString(SourceData->GetFilename()))
		];
	}

	void SInterchangeImportDialogWithPreset::UpdatePipelineTasks()
	{
		TSharedPtr<SWindow, ESPMode::ThreadSafe> OwnerWindow = OwnerWindowWeakPtr.Pin();
		FImportAsyncHelperPtr AsyncHelper = AsyncHelperWeakPtr.Pin();

		if (OwnerWindow.IsValid() && AsyncHelper.IsValid() && PresetAsset)
		{
			PipelineTasks.Empty(AsyncHelper->Pipelines.Num());
			for (UInterchangePipelineBase* Pipeline : AsyncHelper->Pipelines)
			{
				TWeakObjectPtr<UInterchangePipelineBase> WeakPipelinePtr = Pipeline;

				TSharedPtr<FTaskPipeline, ESPMode::ThreadSafe> TaskPipeline = MakeShared<FTaskPipeline, ESPMode::ThreadSafe>(WeakPipelinePtr, AsyncHelperWeakPtr);
				PipelineTasks.Emplace(MoveTemp(TaskPipeline));
			}
		}
	}

	int32 SInterchangeImportDialogWithPreset::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
	{
		int32 Result = SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled);

		// First draw, start the execution of the translation
		if (GetImportStatus() == EImportStatus::DialogOpen && ProceedEvent)
		{
			if (FEvent* Event = ProceedEvent.exchange(nullptr))
			{
				Event->Trigger();
			}
		}

		return Result;
	}

	void SInterchangeImportDialogWithPreset::ApplyPipelineChanges()
	{
		const EExecutionStatus Status = ExecutionStatus.load();
		if (GetImportStatus() == EImportStatus::ReadyToFinalize &&
			EnumHasAnyFlags(Status, EExecutionStatus::TranslationDone) &&
			!EnumHasAnyFlags(Status, EExecutionStatus::TransformationDone))
		{
			RestoreNodeContainer();
			SetImportStatus(EImportStatus::ReadyToTransform);
		}
	}

	UInterchangeImportDialogPipelines* SInterchangeImportDialogWithPreset::GetPipelines()
	{
		return PipelineContainer.Get();
	}

	void SInterchangeImportDialogWithPreset::GetPipelines(TArray<UInterchangePipelineBase*>& OutArray)
	{
		OutArray.Reset();
		if (PipelineContainer)
		{
			OutArray.Reserve(PipelineContainer->Pipelines.Num());
			for (const TObjectPtr<UInterchangePipelineBase>& Pipeline : PipelineContainer->Pipelines)
			{
				OutArray.Add(Pipeline);
			}
		}
	}

	bool SInterchangeImportDialogWithPreset::IsCancellingTranslation() const
	{
		TUniqueLock Lock(PromiseFutureMutex);
		return PromiseFuture.IsValid() ? bOperationCanceled && !PromiseFuture.IsReady() : false;
	}

	bool SInterchangeImportDialogWithPreset::IsTranslationStoppable() const
	{
		TUniqueLock Lock(PromiseFutureMutex);
		return PromiseFuture.IsValid() && !PromiseFuture.IsReady() && !bOperationCanceled;
	}

	bool SInterchangeImportDialogWithPreset::LaunchImport()
	{
		using namespace UE::Interchange;

		TSharedPtr<SWindow, ESPMode::ThreadSafe> OwnerWindow = OwnerWindowWeakPtr.Pin();
		FImportAsyncHelperPtr AsyncHelper = GetAsyncHelper();
		
		if (!OwnerWindow.IsValid() || !AsyncHelper.IsValid() || !PresetAsset)
		{
			return false;
		}

		// Without multithreading, the tasks below run inline and block on the first paint of a window that is only
		// shown once this returns
		if (!FPlatformProcess::SupportsMultithreading())
		{
			return false;
		}

		// Sets here rather than in Construct: only a launched import opens the modal window whose close removes it
		if (GEditor != nullptr && GEditor->Trans != nullptr)
		{
			GEditor->Trans->SetUndoBarrier();
		}

		TranslatorTask = MakeShared<FTaskTranslator, ESPMode::ThreadSafe>(0/*SourceDataIndex*/, AsyncHelperWeakPtr);

		UpdatePipelineTasks();

		constexpr bool bIsManualReset = false;
		FEvent* ProceedEventLocal = FPlatformProcess::GetSynchEventFromPool(bIsManualReset);
		ProceedEvent = ProceedEventLocal;
		
		FImportDialogWithPresetWeak ThisWeakPtr(StaticCastWeakPtr<SInterchangeImportDialogWithPreset>(AsWeak()));

		TSharedPtr<TPromise<bool>> Promise = MakeShared<TPromise<bool>>();

		// Both tasks below block for as long as the dialog is open, so each gets a dedicated thread rather than a task graph worker.
		// Holding workers that long starves the engine of them, the render command pipes included, which stalls the game thread in FlushRenderingCommands.
		TFuture<bool> Future = Promise->GetFuture();
		Future.Next([ThisWeakPtr, ProceedEventLocal](bool Value)
		{
			Async(EAsyncExecution::Thread, [ThisWeakPtr, ProceedEventLocal]()
				{
					ProceedEventLocal->Wait();

					if (FImportDialogWithPresetPtr ThisPtr = ThisWeakPtr.Pin())
					{
						ThisPtr->SetImportStatusAsync(EImportStatus::ReadyToTranslate);
						ReleaseDialogOnGameThread(MoveTemp(ThisPtr));
					}

					FPlatformProcess::ReturnSynchEventToPool(ProceedEventLocal);
				});
		});

		// Raised here on the game thread, not by the task, so that CloseDialogInternal clearing it is always ordered
		// after. If the dialog is closed before the task gets to run, the task must see the cleared flag and exit
		// instead of overwriting it and waiting on a status that will never change again.
		bImportTaskIsRunning = true;

		Async(EAsyncExecution::Thread, [ThisWeakPtr, Promise]()
		{
			// The loop this runs keeps polling the dialog's state until the dialog clears
			// bImportTaskIsRunning, which can happen after the dialog itself is gone.
			if (FImportDialogWithPresetPtr ThisPtr = ThisWeakPtr.Pin())
			{
				ThisPtr->StartAsyncImport(Promise);
				ReleaseDialogOnGameThread(MoveTemp(ThisPtr));
			}
		});

		return true;
	}

	FText SInterchangeImportDialogWithPreset::GetExecuteButtonTooltip() const
	{
		if (IsTranslationStoppable())
		{
			return NSLOCTEXT("ImportDialogWithPreset", "ExecuteButton_StopTranslation_Tooltip", "Stop the translation in progress");
		}

		if (IsCancellingTranslation())
		{
			return NSLOCTEXT("ImportDialogWithPreset", "RerunButton_TranslationRunning_Tooltip", "Waiting for the translation to finish.");
		}

		switch (GetImportStatus())
		{
			case EImportStatus::Translating:
			case EImportStatus::Transforming:
			{
				return NSLOCTEXT("ImportDialogWithPreset", "ExecuteButton_Rerun_Tooltip", "Rerun the last interrupted step");
			}

		}

		if (HasChanges())
		{
			return NSLOCTEXT("ImportDialogWithPreset", "ExecuteButton_HasChanges", "Apply Changes");
		}

		return FText::GetEmpty();
	}

	FText SInterchangeImportDialogWithPreset::GetExecuteButtonText() const
	{
		if (IsTranslationStoppable())
		{
			return NSLOCTEXT("ImportDialogWithPreset", "ExecuteButton_StopTranslation", "Stop Translation");
		}

		switch (GetImportStatus())
		{
			case EImportStatus::Translating:
			case EImportStatus::Transforming:
			{
				return NSLOCTEXT("ImportDialogWithPreset", "ExecuteButton_Rerun", "Rerun");
			}
		}

		if (HasChanges())
		{
			return NSLOCTEXT("ImportDialogWithPreset", "ExecuteButton_HasChanges", "Apply Changes");
		}

		return FText::GetEmpty();
	}

	EVisibility SInterchangeImportDialogWithPreset::GetExecuteButtonVisibility() const
	{
		if (IsCancellingTranslation())
		{
			return EVisibility::Visible;
		}

		switch (GetImportStatus())
		{
			case EImportStatus::Translating:
			{
				// Only show button if translator is cancellable
				return TranslatorTask->SupportsCancellation() ? EVisibility::Visible : EVisibility::Collapsed;
			}
		}

		return HasChanges() ? EVisibility::Visible : EVisibility::Collapsed;
	}

	FReply SInterchangeImportDialogWithPreset::ExecuteOperation()
	{
		// The user took over the operation, an import waiting on it must not start on its own
		bImportAfterApply = false;

		if (IsTranslationStoppable())
		{
			OnProcessCanceled();

			return FReply::Handled();
		}

		// If applicable, resume the last interrupted task
		switch (GetImportStatus())
		{
			case EImportStatus::Translating:
			{
				SetImportStatus(EImportStatus::ReadyToTranslate);
				return FReply::Handled();
			}

			case EImportStatus::Transforming:
			{
				RestoreNodeContainer();
				SetImportStatus(EImportStatus::ReadyToTransform);
				return FReply::Handled();
			}
		}

		// #import_ui Dependent on mechanism to cache result of last step
		if (!EnumHasAnyFlags(ExecutionStatus.load(), EExecutionStatus::TranslationDone))
		{
			SetImportStatus(EImportStatus::ReadyToTranslate);
		}
		else if (!EnumHasAnyFlags(ExecutionStatus.load(), EExecutionStatus::TransformationDone))
		{
			RestoreNodeContainer();
			SetImportStatus(EImportStatus::ReadyToTransform);
		}

		return FReply::Handled();
	}

	void SInterchangeImportDialogWithPreset::OnWindowClosed(const TSharedRef<SWindow>& ClosedWindow)
	{
		CloseDialogInternal(ECloseEventType::WindowClosing);
	}

	FString SInterchangeImportDialogWithPreset::GetSourceFilename() const
	{
		if (FImportAsyncHelperPtr AsyncHelper = AsyncHelperWeakPtr.Pin())
		{
			return AsyncHelper->SourceDatas.Num() > 0 ? AsyncHelper->SourceDatas[0]->GetFilename() : FString();
		}

		return FString();
	}

	bool SInterchangeImportDialogWithPreset::IsSceneImport() const
	{
		if (FImportAsyncHelperPtr AsyncHelper = AsyncHelperWeakPtr.Pin())
		{
			return AsyncHelper->TaskData.ImportType == UE::Interchange::EImportType::ImportType_Scene ? true : false;
		}

		return false;
	}

	FImportAsyncHelperPtr SInterchangeImportDialogWithPreset::GetAsyncHelper() const
	{
		if (FImportAsyncHelperPtr AsyncHelper = AsyncHelperWeakPtr.Pin())
		{
			if (!AsyncHelper->Translators.IsValidIndex(0))
			{
				return {};
			}

			bool bTaskContextIsValid = AsyncHelper->Translators[0] != nullptr && AsyncHelper->Translators[0]->SourceData != nullptr;
			bTaskContextIsValid &= AsyncHelper->IsBaseNodeContainerValid(0);
			bTaskContextIsValid &= AsyncHelper->HasValidAssetImportResults();

			return bTaskContextIsValid ? MoveTemp(AsyncHelper) : FImportAsyncHelperPtr();
		}

		return {};
	}

	TSharedRef<SWidget> SInterchangeImportDialogWithPreset::GetFooterSection()
	{
		FText ReuseSettingsTooltipText = NSLOCTEXT("ImportDialogWithPreset", "InspectorGraphWindow_ReuseSettingsTooltipText", "When importing multiple files this checkbox allow users to use the same settings for source of the same extension.");

		return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.Padding(0.f, 0.f)
		.AutoWidth()
		[
			IDocumentation::Get()->CreateAnchor(FString("interchange-framework-in-unreal-engine"))
		]
		+ SHorizontalBox::Slot()
		.Padding(4.f, 0.f)
		.AutoWidth()
		[
			SNew(SHorizontalBox)
			.ToolTipText(NSLOCTEXT("ImportDialogWithPreset", "InspectorGraphWindow_ReuseSettingsToolTip", "When importing multiple files, keep the same import settings for every file or open the settings dialog for each file."))
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.HAlign(HAlign_Left)
			.VAlign(VAlign_Center)
			.Padding(4.f, 0.f)
			[
				SNew(STextBlock)
				.IsEnabled(this, &SInterchangeImportDialogWithPreset::IsImportButtonEnabled)
				.Text(NSLOCTEXT("ImportDialogWithPreset", "InspectorGraphWindow_ReuseSettings", "Use the same settings for subsequent files"))
				.ToolTipText(ReuseSettingsTooltipText)
			]
			+ SHorizontalBox::Slot()
			.Padding(4.f, 0.f)
			[
				SAssignNew(UseSameSettingsForAllCheckBox, SCheckBox)
				.IsChecked(true)
				.IsEnabled(this, &SInterchangeImportDialogWithPreset::IsImportButtonEnabled)
			]
		]
		+ SHorizontalBox::Slot()
		.MinWidth(150.0f)
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Center)
		[
			SNew(SUniformGridPanel)
			.SlotPadding(FMargin(4.f, 0.f))
			+ SUniformGridPanel::Slot(0, 0)
			[
				SNew(SBox)
				.MinDesiredWidth(150.f)
				[
					SNew(SPrimaryButton)
					.Text(this, &SInterchangeImportDialogWithPreset::GetExecuteButtonText)
					.ToolTipText(this, &SInterchangeImportDialogWithPreset::GetExecuteButtonTooltip)
					.Visibility(this, &SInterchangeImportDialogWithPreset::GetExecuteButtonVisibility)
					.IsEnabled(this, &SInterchangeImportDialogWithPreset::IsExecuteButtonEnabled)
					.OnClicked(this, &SInterchangeImportDialogWithPreset::ExecuteOperation)
				]
			]
			+ SUniformGridPanel::Slot(1, 0)
			[
				SNew(SBox)
				.MinDesiredWidth(150.f)
				[
					SNew(SPrimaryButton)
					.Text(NSLOCTEXT("ImportDialogWithPreset", "FooterSection_Import", "Import"))
					.Icon_Lambda([this]() -> const FSlateBrush*
					{
						return ConflictInfos.IsEmpty() ? nullptr : FAppStyle::GetBrush("Icons.Warning");
					})
					.ToolTipText(this, &SInterchangeImportDialogWithPreset::GetImportButtonTooltip)
					.IsEnabled(this, &SInterchangeImportDialogWithPreset::IsImportButtonEnabled)
					.OnClicked(this, &SInterchangeImportDialogWithPreset::OnCloseDialog, ECloseEventType::PrimaryButton)
				]
			]
			+ SUniformGridPanel::Slot(2, 0)
			[
				SNew(SBox)
				.MinDesiredWidth(150.f)
				[
					SNew(SButton)
					.HAlign(HAlign_Center)
					.Text(NSLOCTEXT("ImportDialogWithPreset", "InspectorGraphWindow_Cancel", "Cancel"))
					.OnClicked(this, &SInterchangeImportDialogWithPreset::OnCloseDialog, ECloseEventType::Cancel)
				]
			]
		];
	}

	TSharedRef<SWidget> SInterchangeImportDialogWithPreset::GetSearchSection()
	{
		return SNew(SSearchBox)
		.HintText(NSLOCTEXT("ImportDialogWithPreset", "SearchSettings_HintText", "Search Settings"))
		.ToolTipText(NSLOCTEXT("ImportDialogWithPreset", "SearchSettings_ToolTip", "Filter the conflicts, translator and common settings shown below."))
		.OnTextChanged(this, &SInterchangeImportDialogWithPreset::OnSearchTextChanged);
	}

	void SInterchangeImportDialogWithPreset::OnSearchTextChanged(const FText& NewText)
	{
		if (TranslatorSection.IsValid())
		{
			TranslatorSection->SetSearchText(NewText);
		}

		if (CommonSection.IsValid())
		{
			CommonSection->SetSearchText(NewText);
		}

		if (ConflictSection.IsValid())
		{
			ConflictSection->SetSearchText(NewText);
		}
	}

	TSharedRef<SWidget> SInterchangeImportDialogWithPreset::GetTuningSection()
	{
		FImportDialogWithPresetWeak ThisWeakPtr(StaticCastWeakPtr<SInterchangeImportDialogWithPreset>(AsWeak()));

		TranslatorSection = SNew(SInterchangeImportDialogTranslatorSection, ThisWeakPtr, PresetAsset.Get());
		CommonSection = SNew(SInterchangeImportDialogCommonSection, ThisWeakPtr, PresetAsset.Get());
		PreviewSection = SNew(SInterchangeImportDialogPreviewSection, ThisWeakPtr, PresetAsset.Get());
		ConflictSection = SNew(SInterchangeImportDialogConflictSection, ThisWeakPtr, PresetAsset.Get());

		TSharedRef<SSplitter> TuningSection = SNew(SSplitter)
			.Orientation(Orient_Vertical)
			.Style(&FInterchangeImportDialogStyle::Get().GetWidgetStyle<FSplitterStyle>("Splitter.Section"))
			.PhysicalSplitterHandleSize(0.f)
			.HitDetectionSplitterHandleSize(5.f);

		// The translator and common settings share one scrolling area.
		// The preview section that follows keeps its own.
		TSharedRef<SScrollBox> SettingsScrollBox = SNew(SScrollBox)
			.Orientation(Orient_Vertical)
			.ScrollBarAlwaysVisible(false);

		SettingsScrollBox->AddSlot()
		[
			ConflictSection.ToSharedRef()
		];

		if (!TranslatorSection->IsSectionEmpty())
		{
			SettingsScrollBox->AddSlot()
			[
				TranslatorSection.ToSharedRef()
			];
		}

		SettingsScrollBox->AddSlot()
		[
			CommonSection.ToSharedRef()
		];

		// When collapsed the area is just a stack of headers, so the slot is sized to its content and the preview section sits right
		// at the end of those headers
		TWeakPtr<SSplitter> TuningSectionWeak = TuningSection;
		TWeakPtr<SScrollBox> SettingsScrollBoxWeak = SettingsScrollBox;

		const float CoefficientTotal = SettingsSectionFillValue + PreviewSectionFillValue;
		const float SettingsShareRatio = CoefficientTotal > 0.f ? SettingsSectionFillValue / CoefficientTotal : 0.f;

		auto DoSettingsFitTheirShare = [TuningSectionWeak, SettingsScrollBoxWeak, SettingsShareRatio]() -> bool
		{
			TSharedPtr<SSplitter> Splitter = TuningSectionWeak.Pin();
			TSharedPtr<SScrollBox> ScrollBox = SettingsScrollBoxWeak.Pin();

			if (!Splitter.IsValid() || !ScrollBox.IsValid() || SettingsShareRatio <= 0.f)
			{
				return false;
			}

			const float Share = Splitter->GetTickSpaceGeometry().GetLocalSize().Y * SettingsShareRatio;
			return ScrollBox->GetDesiredSize().Y <= Share;
		};

		TuningSection->AddSlot()
		.SizeRule_Lambda([DoSettingsFitTheirShare]()
			{
				return DoSettingsFitTheirShare() ? SSplitter::SizeToContent : SSplitter::FractionOfParent;
			})
		.Value_Lambda([this]() { return SettingsSectionFillValue; })
		.MinSize_Lambda([DoSettingsFitTheirShare]()
			{
				return DoSettingsFitTheirShare() ? 0.f : 40.f;
			})
		.OnSlotResized_Lambda([this](float NewFillValue)
			{
				SettingsSectionFillValue = NewFillValue;
			})
		[
			SettingsScrollBox
		];

		// Same thing as the settings area: collapsing the preview category shrinks the slot to the category header.
		TuningSection->AddSlot()
		.SizeRule_Lambda([PreviewSectionPtr = StaticCastSharedPtr<SInterchangeImportDialogPreviewSection>(PreviewSection)]()
			{
				return !PreviewSectionPtr.IsValid() || PreviewSectionPtr->IsPreviewExpanded() ? SSplitter::FractionOfParent : SSplitter::SizeToContent;
			})
		.Value_Lambda([this]() { return PreviewSectionFillValue; })
		.MinSize_Lambda([PreviewSectionPtr = StaticCastSharedPtr<SInterchangeImportDialogPreviewSection>(PreviewSection)]()
			{
				return !PreviewSectionPtr.IsValid() || PreviewSectionPtr->IsPreviewExpanded() ? 90.f : 0.f;
			})
		.OnSlotResized_Lambda([this](float NewFillValue)
			{
				PreviewSectionFillValue = NewFillValue;
			})
		[
			PreviewSection.ToSharedRef()
		];

		// The preview section is the last one
		TuningSection->AddSlot()
		.SizeRule(SSplitter::FractionOfParent)
		.Value_Lambda([this]() { return PreviewSectionFillValue; })
		.MinSize(0.f)
		.Resizable(false)
		[
			SNew(SBox)
			.Visibility_Lambda([PreviewSectionPtr = StaticCastSharedPtr<SInterchangeImportDialogPreviewSection>(PreviewSection)]()
				{
					return !PreviewSectionPtr.IsValid() || PreviewSectionPtr->IsPreviewExpanded() ? EVisibility::Collapsed : EVisibility::HitTestInvisible;
				})
		];

		return TuningSection;
	}

	void SInterchangeImportDialogWithPreset::CloseDialogInternal(const ECloseEventType CloseEventType)
	{
		using namespace UE::Interchange;

		if (IsDialogClosed())
		{
			return;
		}

		bImportTaskIsRunning = false;

		if (CloseEventType == ECloseEventType::Cancel || CloseEventType == ECloseEventType::WindowClosing)
		{
			OnProcessCanceled(true);

			// In case, SInterchangeImportDialogWithPreset is closed before it ever paints
			if (CloseEventType == ECloseEventType::WindowClosing && ProceedEvent.load() != nullptr)
			{
				ProceedEvent.load()->Trigger();
			}
		}

		const bool bImportRequested = (CloseEventType == ECloseEventType::PrimaryButton) && (GetImportStatus() == EImportStatus::ReadyToFinalize);

		// Changes are only taken through Apply Changes.
		// The import and the cached settings don't get the ones that were not applied.
		const bool bCachePendingChanges = !HasChanges() || GetImportStatus() == EImportStatus::Transforming;
		if (!bCachePendingChanges)
		{
			RestoreAppliedSettings();
		}

		// Handed over before the status change below, which is what resumes the import task.
		// Only the reimport of a mesh gets it, as that is the only reimport whose preset holds the build settings of the asset,
		// see SetBuildSettingsFromMesh. Other reimports keep the build settings of the reimported assets.
		if (bImportRequested && PresetAsset.IsValid())
		{
			if (FImportAsyncHelperPtr AsyncHelper = AsyncHelperWeakPtr.Pin())
			{
				const UObject* ReimportObject = AsyncHelper->TaskData.ReimportObject;
				if (!AsyncHelper->TaskData.bIsReimport || Cast<UStaticMesh>(ReimportObject) || Cast<USkeletalMesh>(ReimportObject))
				{
					AsyncHelper->ImportPreset = (!bCachePendingChanges && AppliedPresetAsset) ? AppliedPresetAsset.Get() : PresetAsset.Get();
				}
			}
		}

		const EImportStatus ClosingStatus = bImportRequested ? EImportStatus::ImportRequested : EImportStatus::ImportCanceled;
		SetImportStatus(ClosingStatus);

		// bImportTaskIsRunning was cleared above, wake the task so it exits even if the status didn't change
		WakeImportTask();

		if (CloseEventType != ECloseEventType::WindowClosing)
		{
			if (TSharedPtr<SWindow> OwnerWindowPin = OwnerWindowWeakPtr.Pin())
			{
				OwnerWindowPin->GetOnWindowClosedEvent().RemoveAll(this);
				OwnerWindowPin->RequestDestroyWindow();
			}
		}

		OwnerWindowWeakPtr = nullptr;

		if (FImportAsyncHelperPtr AsyncHelper = AsyncHelperWeakPtr.Pin())
		{
			// Save the settings only if its not a re-import nor an override
			if (!AsyncHelper->TaskData.bIsReimport && !AsyncHelper->TaskData.bIsOverride)
			{
				CachePreset(bCachePendingChanges);
			}
		}

		if (GEditor != nullptr && GEditor->Trans != nullptr)
		{
			GEditor->Trans->RemoveUndoBarrier();
		}
	}

	bool SInterchangeImportDialogWithPreset::IsImportButtonEnabled() const
	{
		// Only enable if translation and pipelines' execution have been performed
		return GetImportStatus() == EImportStatus::ReadyToFinalize;
	}

	EImportStatus SInterchangeImportDialogWithPreset::GetImportStatus() const
	{
		return GetImportStatusFromChange(ImportStatus.load(std::memory_order_acquire));
	}

	bool SInterchangeImportDialogWithPreset::IsDialogClosed() const
	{
		const EImportStatus Status = GetImportStatus();
		return Status == EImportStatus::ImportCanceled || Status == EImportStatus::ImportRequested;
	}

	bool SInterchangeImportDialogWithPreset::IsExecuteButtonEnabled() const
	{
		if (IsTranslationStoppable())
		{
			return true;
		}

		if (IsCancellingTranslation())
		{
			return false;
		}


		switch (GetImportStatus())
		{
			case EImportStatus::Translating:
			case EImportStatus::Transforming:
			{
				return true;
			}
		}

		return HasChanges();
	}

	FText SInterchangeImportDialogWithPreset::GetImportButtonTooltip() const
	{
		switch (GetImportStatus())
		{
		case EImportStatus::ReadyToTranslate:
			return NSLOCTEXT("ImportDialogWithPreset", "Translate_Tooltip", "Ready to translate");
		case EImportStatus::Translating:
			return NSLOCTEXT("ImportDialogWithPreset", "Translating_Tooltip", "Translating");
		case EImportStatus::ReadyToTransform:
			return NSLOCTEXT("ImportDialogWithPreset", "Transform_Tooltip", "Ready to transform translated nodes");
		case EImportStatus::Transforming:
			return NSLOCTEXT("ImportDialogWithPreset", "Transforming_Tooltip", "Transforming");
		case EImportStatus::ReadyToFinalize:
			if (!ConflictInfos.IsEmpty())
			{
				return FText::Format(NSLOCTEXT("ImportDialogWithPreset", "Finish_ConflictTooltip", "Run factories on associated factory nodes. {0} conflict(s) were found, see the Conflicts section."), ConflictInfos.Num());
			}
			return NSLOCTEXT("ImportDialogWithPreset", "Finish_Tooltip", "Run factories on associated factory nodes");
		case EImportStatus::RunningTest:
			return NSLOCTEXT("ImportDialogWithPreset", "RunningTest_Tooltip", "Save Config");
		}

		return NSLOCTEXT("ImportDialogWithPreset", "DefaultStatus_Tooltip", "Unknown");
	}

	UInterchangeImportPresetAsset* SInterchangeImportDialogWithPreset::SetPresetAsset(const UInterchangeImportPresetAsset* InPresetAsset)
	{
		using namespace UE::Interchange;

		if (InPresetAsset)
		{
			if (FImportAsyncHelperPtr AsyncHelper = GetAsyncHelper())
			{
				// Only committed once the preset is taken, as the cache section is keyed on both the path and PresetAsset
				FSoftObjectPath NewSourcePresetPath(InPresetAsset);

				UInterchangeImportPresetAsset* NewPresetAsset = NewObject<UInterchangeImportPresetAsset>(GetTransientPackageAsObject());

				if (!ensure(NewPresetAsset->DeepCopy(InPresetAsset)))
				{
					return nullptr;
				}

				NewPresetAsset->SetTranslatorClass(AsyncHelper->Translators[0]->GetClass());
				NewPresetAsset->SetTranslatorSettings(InPresetAsset->GetTranslatorSettings());

				// Update the AsyncHelper with the new pipeline objects
				TArray<UObject*> PipelineObjects;
				NewPresetAsset->GetPipelineObjects(PipelineObjects);

				AsyncHelper->SetPipelinesFromObject(PipelineObjects);

				// During an import the settings belong to the preset on disk, for a reimport or an override we only show what was given
				if (GetImportStatus() == EImportStatus::DialogOpen && !AsyncHelper->TaskData.bIsReimport && !AsyncHelper->TaskData.bIsOverride)
				{
					bPresetRestoredFromCache = FInterchangeImportDialogSettingsCache::Restore(NewSourcePresetPath, *NewPresetAsset, AsyncHelper->Pipelines);
				}

				// The translator holds its own reference to the settings object, so it has to be pointed at the
				// restored values the way OnTranslationSettingsChanged points it at edited ones.
				if (UInterchangeTranslatorSettings* TranslatorSettings = NewPresetAsset->GetTranslatorSettings())
				{
					AsyncHelper->Translators[0]->SetSettings(TranslatorSettings);
				}

				AsyncHelper->UpdateOriginalPipelines();

				PipelineContainer->Pipelines = AsyncHelper->Pipelines;
				SourcePresetPath = MoveTemp(NewSourcePresetPath);
				PresetAsset = TStrongObjectPtr<UInterchangeImportPresetAsset>(NewPresetAsset);

				// What was applied belongs to the previous preset, the new one has no applied run until it is transformed
				ClearAppliedSettings();
				bImportAfterApply = false;
				ResetConflicts();

				// When the dialog is opening, all sections have not been created yet
				if (GetImportStatus() != EImportStatus::DialogOpen)
				{
					auto ApplyPresetToSection = [this](TSharedPtr<SImportDialogSectionBase>& Section)
						{
							if (Section.IsValid())
							{
								Section->SetPresetAsset(this->PresetAsset.Get());
							}
						};

					ApplyPresetToSection(TranslatorSection);
					ApplyPresetToSection(CommonSection);
					ApplyPresetToSection(PreviewSection);

					UpdatePipelineTasks();

					ExecutionStatus = EExecutionStatus::NothingDone;
					SetImportStatus(EImportStatus::ReadyToTranslate);
				}

				return PresetAsset.Get();
			}
		}

		return nullptr;
	}

	void SInterchangeImportDialogWithPreset::CachePreset(bool bCachePendingChanges)
	{
		const UInterchangeImportPresetAsset* PresetToCache = bCachePendingChanges ? PresetAsset.Get() : AppliedPresetAsset.Get();
		if (PresetToCache && PipelineContainer.IsValid())
		{
			FInterchangeImportDialogSettingsCache::Save(SourcePresetPath, *PresetToCache, PipelineContainer->Pipelines);
		}
	}

	void SInterchangeImportDialogWithPreset::ClearCachedPreset()
	{
		FImportAsyncHelperPtr AsyncHelper = AsyncHelperWeakPtr.Pin();
		const bool bReimportOrOverride = AsyncHelper ? AsyncHelper->TaskData.bIsReimport || AsyncHelper->TaskData.bIsOverride : false;

		if (PresetAsset.IsValid() && !bReimportOrOverride)
		{
			FInterchangeImportDialogSettingsCache::Clear(SourcePresetPath, *PresetAsset.Get());
		}

		bPresetRestoredFromCache = false;
	}

	bool SInterchangeImportDialogWithPreset::ApplyPipelinesToPresetAsset()
	{
		using namespace UE::Interchange;

		FImportAsyncHelperPtr AsyncHelper = AsyncHelperWeakPtr.Pin();
		if (!AsyncHelper.IsValid() || !PresetAsset.IsValid())
		{
			return false;
		}

		// Python pipeline instances cannot be stored as they are. The original pipelines wrap them in assets that can,
		// and are the same objects as the edited pipelines otherwise.
		AsyncHelper->UpdateOriginalPipelines();

		return PresetAsset->SetPipelineObjects(AsyncHelper->OriginalPipelines);
	}

	FImportDialogWithPresetWeak SInterchangeImportDialogWithPreset::AsWeakDialog()
	{
		return StaticCastWeakPtr<SInterchangeImportDialogWithPreset>(AsWeak());
	}

	void SInterchangeImportDialogWithPreset::SetImportStatus(EImportStatus NewImportStatus)
	{
		if (!ensure(IsInGameThread()))
		{
			SetImportStatusAsync(NewImportStatus);
			return;
		}

		if (IsDialogClosed())
		{
			return;
		}

		// Prevent any change while translating
		if (NewImportStatus == EImportStatus::Translating)
		{
			PresetSection->SetEnabled(false);
			TranslatorSection->SetEnabled(false);
		}
		else
		{
			PresetSection->SetEnabled(true);
			TranslatorSection->SetEnabled(true);
		}

		PresetSection->OnImportStatusChanged(NewImportStatus);
		TranslatorSection->OnImportStatusChanged(NewImportStatus);
		CommonSection->OnImportStatusChanged(NewImportStatus);
		PreviewSection->OnImportStatusChanged(NewImportStatus);
		if (ConflictSection.IsValid())
		{
			ConflictSection->OnImportStatusChanged(NewImportStatus);
		}

		const bool bImportStatusChanged = GetImportStatus() != NewImportStatus;

		// Asking again for a step that is still pending must not start it twice, so only an actual change reaches the task
		if (bImportStatusChanged)
		{
			NotifyImportTask(NewImportStatus);
		}

		Invalidate(EInvalidateWidgetReason::LayoutAndVolatility);
	}

	void SInterchangeImportDialogWithPreset::SetImportStatusAsync(EImportStatus NewImportStatus)
	{
		if (IsInGameThread())
		{
			SetImportStatus(NewImportStatus);
		}
		else
		{
			// The dialog can be closed and destroyed before the game thread gets to this, so the update
			// is dropped rather than applied to a dead widget.
			AsyncTask(ENamedThreads::GameThread, [ThisWeakPtr = AsWeakDialog(), NewImportStatus]
					  {
						  if (FImportDialogWithPresetPtr ThisPtr = ThisWeakPtr.Pin())
						  {
							  ThisPtr->SetImportStatus(NewImportStatus);
						  }
					  });
		}
	}

	void SInterchangeImportDialogWithPreset::NotifyImportTask(EImportStatus NewImportStatus)
	{
		// Only written in the Game Thread so the load and store cannot interleave with another write
		check(IsInGameThread());

		const uint32 NewChange = MakeImportStatusChange(ImportStatus.load(std::memory_order_relaxed), NewImportStatus);
		ImportStatus.store(NewChange, std::memory_order_release);
		ImportStatus.notify_all();
	}

	void SInterchangeImportDialogWithPreset::WakeImportTask()
	{
		// Bumps the change count only, so the task wakes up without the status changing
		NotifyImportTask(GetImportStatus());
	}

	FReply SInterchangeImportDialogWithPreset::OnCloseDialog(const ECloseEventType CloseEventType)
	{
		if (CloseEventType == ECloseEventType::PrimaryButton && GetImportStatus() == EImportStatus::ReadyToFinalize && HasChanges() && ShouldApplyChanges())
		{
			ExecuteOperation();

			// Set after, as ExecuteOperation clears it
			bImportAfterApply = true;
			return FReply::Handled();
		}

		CloseDialogInternal(CloseEventType);
		return FReply::Handled();
	}

	bool SInterchangeImportDialogWithPreset::ShouldApplyChanges() const
	{
		const FString IniSettingName = TEXT("InterchangeImportDialog_ApplyPendingChangesBeforeImport");

		// In case the users don't want to show the pop-up again it will last until next UE session
		// FSuppressableWarningDialog::EMode::DontPersistSuppressionAcrossSessions doesn't have the same behavior
		static bool bSuppressionResetThisSession = false;
		if (!bSuppressionResetThisSession)
		{
			bSuppressionResetThisSession = true;
			GConfig->SetBool(TEXT("SuppressableDialogs"), *IniSettingName, false, GEditorPerProjectIni);
		}

		FSuppressableWarningDialog::FSetupInfo SetupInfo(
			NSLOCTEXT("ImportDialogWithPreset", "PendingChanges_Message", "Some settings were changed since they were last applied.\nDo you want to apply them before importing?"),
			NSLOCTEXT("ImportDialogWithPreset", "PendingChanges_Title", "Pending Changes"),
			IniSettingName);
		SetupInfo.ConfirmText = NSLOCTEXT("ImportDialogWithPreset", "PendingChanges_Apply", "Apply and Import");
		SetupInfo.CancelText = NSLOCTEXT("ImportDialogWithPreset", "PendingChanges_DontApply", "Import Without Applying");
		SetupInfo.CheckBoxText = NSLOCTEXT("ImportDialogWithPreset", "PendingChanges_DontAskAgain", "Don't ask again, always use this answer");
		SetupInfo.DialogMode = FSuppressableWarningDialog::EMode::PersistUserResponse;

		const FSuppressableWarningDialog PendingChangesDialog(SetupInfo);
		return PendingChangesDialog.ShowModal() == FSuppressableWarningDialog::Confirm;
	}

	void SInterchangeImportDialogWithPreset::OnProcessCanceled(bool bWait)
	{
		TSharedFuture<void> TranslationFuture = GetPromiseFuture();

		if (TranslationFuture.IsValid())
		{
			bOperationCanceled = true;

			if (FImportAsyncHelperPtr AsyncHelper = GetAsyncHelper())
			{
				TranslatorTask->CancelTask();
				if (bWait)
				{
					if (!TranslationFuture.IsReady())
					{
						// Some translators cannot be interrupted and can take a while to finish, let the user know why the editor is busy
						FScopedSlowTask SlowTask(0.f, NSLOCTEXT("ImportDialogWithPreset", "WaitingForTranslationToFinish", "Waiting for the translation to finish..."));
						constexpr float DialogDelaySeconds = 0.5f;
						SlowTask.MakeDialogDelayed(DialogDelaySeconds);

						while (!TranslationFuture.WaitFor(FTimespan::FromMilliseconds(50.0)))
						{
							SlowTask.TickProgress();
						}
					}
				}
			}
		}
	}

	void SInterchangeImportDialogWithPreset::SetTranslatorSettingsFromPreset()
	{
		ensure(IsInGameThread());

		if (FImportAsyncHelperPtr AsyncHelper; PresetAsset && (AsyncHelper = GetAsyncHelper()))
		{
			if (UInterchangeTranslatorSettings* Settings = PresetAsset->GetTranslatorSettings())
			{
				AsyncHelper->Translators[0]->SetSettings(Settings);
			}
		}
	}

	void SInterchangeImportDialogWithPreset::OnTranslationSettingsChanged()
	{
		SetTranslatorSettingsFromPreset();

		RemoveExecutionStatus(EExecutionStatus::TranslationDone);
		PresetSection->OnPresetAssetDirty();
	}

	void SInterchangeImportDialogWithPreset::OnPresetModified()
	{
		RemoveExecutionStatus(EExecutionStatus::TransformationDone);
		PresetSection->OnPresetAssetDirty();
	}

	void SInterchangeImportDialogWithPreset::StartAsyncImport(TSharedPtr<TPromise<bool>> Promise)
	{
		// Read before the promise is fulfilled
		// Fulfilling it, is what leads to the 1st ReadyToTranslate, which must be seen as a change
		uint32 LastImportStatusChange = ImportStatus.load(std::memory_order_acquire);

		Promise->SetValue(true);

		while (bImportTaskIsRunning)
		{
			ImportStatus.wait(LastImportStatusChange, std::memory_order_acquire);
			LastImportStatusChange = ImportStatus.load(std::memory_order_acquire);

			// Closing the Window wakes the task as well, it must not start a step on its way out
			if (!bImportTaskIsRunning || bOperationCanceled)
			{
				continue;
			}

			const EImportStatus CurrentImportStatus = GetImportStatusFromChange(LastImportStatusChange);

			if (CurrentImportStatus == EImportStatus::ReadyToTranslate)
			{
				LaunchTranslate();
			}
			else if (CurrentImportStatus == EImportStatus::ReadyToTransform)
			{
				LaunchTransform();
			}
		}

		bImportTaskIsRunning = false;
	}

	void SInterchangeImportDialogWithPreset::LaunchTranslate()
	{
		using namespace UE::Interchange;

		if (FImportAsyncHelperPtr AsyncHelper = GetAsyncHelper())
		{
			TGuardValue<bool> CachedRunSynchronous(AsyncHelper->bRunSynchronous, false);
			CachedContainer->Reset();
			AsyncHelper->TranslatorTasks.Reset();

			SetImportStatusAsync(EImportStatus::Translating);

			auto OnSuccessfulTranslation = [this]()
			{
				//Block GC before any UObject access below
				TOptional<FGCScopeGuard> GCScopeGuard;
				if (!IsInGameThread())
				{
					GCScopeGuard.Emplace();
				}

				ExecutionStatus = EExecutionStatus::TranslationDone;

				if (FImportAsyncHelperPtr AsyncHelper = this->GetAsyncHelper())
				{
					constexpr uint64 PipelinePrerequisite = INTERCHANGE_INVALID_TASK_ID;
					AsyncHelper->TranslatorTasks.Add(PipelinePrerequisite);

					{
						FScopeLock ScopeLock(&AsyncHelper->GetBaseNodeContainerLock(0));
						CopyNodeContainer(*AsyncHelper->BaseNodeContainers[0].Get(), *this->CachedContainer);
					}
					this->SetImportStatusAsync(EImportStatus::ReadyToTransform);
				}
			};

			if (TranslatorTask->SupportsCancellation())
			{
				// CancellableExecute runs translators that do not accept cancel requests synchronously, and invokes the callback
				// in both cases, so the callback is the single place where the dialog moves on to the transform step.
				TSharedFuture<void> TranslatorCancelledFuture = TranslatorTask->CancellableExecute([ThisWeakPtr = AsWeakDialog(), OnSuccessfulTranslation]()
				{
					FImportDialogWithPresetPtr ThisPtr = ThisWeakPtr.Pin();
					if (!ThisPtr)
					{
						return;
					}

					// Translation is complete. Reset future
					ThisPtr->SetPromiseFuture(TSharedFuture<void>{});

					if (!ThisPtr->bOperationCanceled)
					{
						OnSuccessfulTranslation();
					}
					else
					{
						AsyncTask(ENamedThreads::GameThread, [ThisWeakPtr]
							{
								FImportDialogWithPresetPtr ThisPtr = ThisWeakPtr.Pin();
								if (!ThisPtr)
								{
									return;
								}

								// The translator released its settings on the cancellation. Done before the sections are
								// enabled again, so that a new translation cannot start without them.
								if (!ThisPtr->IsDialogClosed())
								{
									ThisPtr->SetTranslatorSettingsFromPreset();
								}

								ThisPtr->PresetSection->SetEnabled(true);
								ThisPtr->TranslatorSection->SetEnabled(true);

								if (TSharedPtr<SInterchangeImportDialogPreviewSection> PreviewSectionPtr = StaticCastSharedPtr<SInterchangeImportDialogPreviewSection>(ThisPtr->PreviewSection))
								{
									PreviewSectionPtr->OnOperationStopped();
								}
							});

						ThisPtr->ExecutionStatus = EExecutionStatus::NothingDone;
						ThisPtr->bOperationCanceled = false;
					}

					ReleaseDialogOnGameThread(MoveTemp(ThisPtr));
				});

				SetPromiseFuture(TranslatorCancelledFuture);
			}
			else
			{
				// Non-cancellable translatores run synchronously here.
				// Closing the dialog waits for the translation to finish instead of releasing translator's resources during it.
				TPromise<void> SynchronousTranslationPromise;
				SetPromiseFuture(SynchronousTranslationPromise.GetFuture().Share());
				TranslatorTask->Execute();

				SetPromiseFuture(TSharedFuture<void>{});
				SynchronousTranslationPromise.SetValue();

				if(!bOperationCanceled && !IsDialogClosed())
				{
					OnSuccessfulTranslation();
				}
			}
		}
	}

	void SInterchangeImportDialogWithPreset::LaunchTransform()
	{
		using namespace UE::Interchange;

		// Pipeline must be executed on game thread for the time being
		// To be revisited after thread safety is enforced on UInterchangePipelineBase class
		// Queued work outlives a dialog closed before it is picked up, so the dialog is held weakly here too.
		AsyncTask(ENamedThreads::GameThread, [ThisWeakPtr = AsWeakDialog()]
		{
			FImportDialogWithPresetPtr ThisPtr = ThisWeakPtr.Pin();
			if (!ThisPtr || ThisPtr->IsDialogClosed())
			{
				return;
			}

			if (FImportAsyncHelperPtr AsyncHelper = ThisPtr->AsyncHelperWeakPtr.Pin())
			{
				ThisPtr->SetImportStatus(EImportStatus::Transforming);
				ThisPtr->ResetConflicts();

				// UInterchangePipelineBase::GetConflictInfos runs the pipelines on a duplicated node container of the translated nodes, and they continue pointing at it.
				// Gathering first lets the pipeline tasks put back the container the import hands them afterwards
				ThisPtr->RefreshConflicts();

				AsyncHelper->PipelineTasks.Reset();

				for (TSharedPtr<FTaskPipeline, ESPMode::ThreadSafe>& PipelineTask : ThisPtr->PipelineTasks)
				{
					PipelineTask->Execute();
				}

				// A pipeline showing progress pumps Slate, so the dialog can have been closed while they ran
				if (ThisPtr->IsDialogClosed())
				{
					return;
				}

				if (!ThisPtr->bOperationCanceled)
				{
					// #import_ui : TODO Cache the result of the transform
					// Make sure that the pipeline tasks are not re-executed when the dialog is closed
					constexpr uint64 PipelinePrerequisite = INTERCHANGE_INVALID_TASK_ID;
					for (TSharedPtr<FTaskPipeline, ESPMode::ThreadSafe>& PipelineTask : ThisPtr->PipelineTasks)
					{
						AsyncHelper->PipelineTasks.Add(PipelinePrerequisite);
					}

					ThisPtr->SnapshotAppliedSettings();
					ThisPtr->AddExecutionStatus(EExecutionStatus::TransformationDone);

					ThisPtr->SetImportStatus(EImportStatus::ReadyToFinalize);

					if (ThisPtr->bImportAfterApply)
					{
						ThisPtr->bImportAfterApply = false;

						const bool bImport = ThisPtr->ConflictInfos.IsEmpty()
							|| FMessageDialog::Open(EAppMsgCategory::Warning, EAppMsgType::YesNo, EAppReturnType::No,
								FText::Format(NSLOCTEXT("ImportDialogWithPreset", "ApplyAndImport_ConflictsMessage", "Applying the changes raised {0} conflict(s).\nDo you want to import anyway?\n\nChoose No to review them in the Conflicts section."), ThisPtr->ConflictInfos.Num()),
								NSLOCTEXT("ImportDialogWithPreset", "ApplyAndImport_ConflictsTitle", "Import Conflicts")) == EAppReturnType::Yes;

						if (bImport)
						{
							ThisPtr->CloseDialogInternal(ECloseEventType::PrimaryButton);
						}
					}
				}
				else
				{
					ThisPtr->ExecutionStatus = EExecutionStatus::TranslationDone;
					ThisPtr->ResetConflicts();
				}
			}

			ThisPtr->bOperationCanceled = false;
		});
	}

	bool SInterchangeImportDialogWithPreset::HasChanges() const
	{
		return !EnumHasAllFlags(ExecutionStatus.load(), EExecutionStatus::TranslationAndTransformationDone);
	}

	void SInterchangeImportDialogWithPreset::AddExecutionStatus(EExecutionStatus FlagsToAdd)
	{
		EExecutionStatus Expected = ExecutionStatus.load();
		while (!ExecutionStatus.compare_exchange_weak(Expected, Expected | FlagsToAdd))
		{}
	}

	void SInterchangeImportDialogWithPreset::RemoveExecutionStatus(EExecutionStatus FlagsToRemove)
	{
		EExecutionStatus Expected = ExecutionStatus.load();
		while (!ExecutionStatus.compare_exchange_weak(Expected, Expected & ~FlagsToRemove))
		{}
	}

	UInterchangeBaseNodeContainer* SInterchangeImportDialogWithPreset::GetNodeContainer() const
	{
		if (FImportAsyncHelperPtr AsyncHelper = GetAsyncHelper())
		{
			return AsyncHelper->GetBaseNodeContainer(0);
		}

		return nullptr;
	}

	void SInterchangeImportDialogWithPreset::RestoreNodeContainer()
	{
		if (FImportAsyncHelperPtr AsyncHelper = GetAsyncHelper())
		{
			FScopeLock ScopeLock(&AsyncHelper->GetBaseNodeContainerLock(0));
			CopyNodeContainer(*CachedContainer , *(AsyncHelper->BaseNodeContainers[0]));
		}
	}

	void SInterchangeImportDialogWithPreset::ClearAppliedSettings()
	{
		AppliedPipelineStates.Reset();
		AppliedTranslatorSettings.Reset();
		AppliedPresetAsset.Reset();
	}

	void SInterchangeImportDialogWithPreset::SnapshotAppliedSettings()
	{
		ClearAppliedSettings();

		FImportAsyncHelperPtr AsyncHelper = GetAsyncHelper();
		if (!AsyncHelper)
		{
			return;
		}

		for (UInterchangePipelineBase* Pipeline : AsyncHelper->Pipelines)
		{
			if (!Pipeline)
			{
				continue;
			}

			// Sub-pipelines are instanced under their pipeline and are edited through it
			TArray<UObject*> PipelineObjects{ Pipeline };
			GetObjectsWithOuter(Pipeline, PipelineObjects);

			for (UObject* PipelineObject : PipelineObjects)
			{
				TArray<uint8>& State = AppliedPipelineStates.Emplace_GetRef(PipelineObject, TArray<uint8>()).Value;

				// Not a delta against the defaults, a property still at its default here must be written to be put back
				constexpr bool bIgnoreClassRef = false;
				constexpr bool bIgnoreArchetypeRef = false;
				constexpr bool bDoDelta = false;
				FObjectWriter Writer(PipelineObject, State, bIgnoreClassRef, bIgnoreArchetypeRef, bDoDelta);
			}
		}

		if (AsyncHelper->Translators.IsValidIndex(0) && AsyncHelper->Translators[0])
		{
			if (const UInterchangeTranslatorSettings* TranslatorSettings = AsyncHelper->Translators[0]->GetSettings())
			{
				AppliedTranslatorSettings = TStrongObjectPtr<UInterchangeTranslatorSettings>(DuplicateObject<UInterchangeTranslatorSettings>(TranslatorSettings, GetTransientPackageAsObject()));
			}
		}

		if (PresetAsset.IsValid())
		{
			UInterchangeImportPresetAsset* AppliedPreset = NewObject<UInterchangeImportPresetAsset>(GetTransientPackageAsObject());
			if (AppliedPreset->DeepCopy(PresetAsset.Get()))
			{
				AppliedPresetAsset = TStrongObjectPtr<UInterchangeImportPresetAsset>(AppliedPreset);
			}
		}
	}

	void SInterchangeImportDialogWithPreset::RestoreAppliedSettings()
	{
		for (TPair<TWeakObjectPtr<UObject>, TArray<uint8>>& AppliedPipelineState : AppliedPipelineStates)
		{
			if (UObject* PipelineObject = AppliedPipelineState.Key.Get())
			{
				FObjectReader Reader(PipelineObject, AppliedPipelineState.Value);
			}
		}

		FImportAsyncHelperPtr AsyncHelper = GetAsyncHelper();
		if (AsyncHelper && AppliedTranslatorSettings && AsyncHelper->Translators.IsValidIndex(0) && AsyncHelper->Translators[0])
		{
			AsyncHelper->Translators[0]->SetSettings(AppliedTranslatorSettings.Get());
		}
	}

	TSharedFuture<void> SInterchangeImportDialogWithPreset::GetPromiseFuture() const
	{
		TUniqueLock Lock(PromiseFutureMutex);
		return PromiseFuture;
	}

	void SInterchangeImportDialogWithPreset::SetPromiseFuture(const TSharedFuture<void>& InPromiseFuture)
	{
		TUniqueLock Lock(PromiseFutureMutex);
		// A finished future has nothing left to wait for or cancel, si it's stored as no future at all
		PromiseFuture = (InPromiseFuture.IsValid() && !InPromiseFuture.IsReady()) ? InPromiseFuture : TSharedFuture<void>{};
	}

	void SInterchangeImportDialogWithPreset::RefreshConflicts()
	{
		check(IsInGameThread());

		ConflictInfos.Reset();
		FImportAsyncHelperPtr AsyncHelper = GetAsyncHelper();

		if (AsyncHelper.IsValid() && CachedContainer.IsValid())
		{
			// The pipelines compare the reimported asset against the translated nodes, which the CachedContainer still holds.
			CachedContainer->ComputeChildrenCache();

			for (UInterchangePipelineBase* Pipeline : AsyncHelper->Pipelines)
			{
				if (Pipeline)
				{
					ConflictInfos.Append(Pipeline->GetConflictInfos(AsyncHelper->TaskData.ReimportObject, CachedContainer.Get(), SourceData.Get()));
				}
			}
		}

		NotifyConflictsChanged();
	}

	void SInterchangeImportDialogWithPreset::ResetConflicts()
	{
		if (!ConflictInfos.IsEmpty())
		{
			ConflictInfos.Empty();
			NotifyConflictsChanged();
		}
	}

	void SInterchangeImportDialogWithPreset::NotifyConflictsChanged()
	{
		for (TSharedPtr<SImportDialogSectionBase> Section : { ConflictSection, PreviewSection })
		{
			if (Section.IsValid())
			{
				Section->OnConflictsChanged();
			}
		}
	}
}
