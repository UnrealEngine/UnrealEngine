// Copyright Epic Games, Inc. All Rights Reserved.

#include "SNiagaraStatelessEmitterTemplateWidgets.h"
#include "NiagaraStatelessEmitterTemplateAsset.h"
#include "Stateless/NiagaraStatelessCommon.h"
#include "Stateless/NiagaraStatelessEmitterTemplate.h"
#include "Stateless/NiagaraStatelessModule.h"
#include "ViewModels/NiagaraStatelessEmitterTemplateViewModel.h"
#include "Widgets/NiagaraHLSLSyntaxHighlighter.h"
#include "Widgets/SNiagaraParameterName.h"
#include "NiagaraEditorUtilities.h"

#include "ComputeFramework/ComputeKernelCompileResult.h"
#include "ComputeFramework/ComputeKernelShader.h"
#include "Shader.h"
#include "UObject/UObjectIterator.h"
#include "Components/VerticalBox.h"
#include "DragAndDrop/DecoratedDragDropOp.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"
#include "Styling/AppStyle.h"
#include "DetailsViewArgs.h"
#include "IDetailsView.h"
#include "PropertyEditorModule.h"


#define LOCTEXT_NAMESPACE "NiagaraStatelessEmitterTemplateWidgets"

/////////////////////////////////////////////////////////////////////////////////////////////////////////////// 

namespace NiagaraStatelessEmitterTemplateModulesPrivate
{
	FText GetModuleDisplayName(const UClass* ModuleClass)
	{
		if (!ModuleClass)
		{
			return LOCTEXT("UnknownModule", "Unknown");
		}
		const FText Display = ModuleClass->GetDisplayNameText();
		if (!Display.IsEmpty())
		{
			return Display;
		}
		FString Name = ModuleClass->GetName();
		Name.RemoveFromStart(TEXT("NiagaraStatelessModule_"));
		return FText::FromString(Name);
	}

	class FStatelessModuleDragDropOp : public FDecoratedDragDropOp
	{
	public:
		DRAG_DROP_OPERATOR_TYPE(FStatelessModuleDragDropOp, FDecoratedDragDropOp)

		int32 SourceIndex = INDEX_NONE;

		static TSharedRef<FStatelessModuleDragDropOp> New(int32 InSourceIndex, FText InLabel)
		{
			TSharedRef<FStatelessModuleDragDropOp> Op = MakeShared<FStatelessModuleDragDropOp>();
			Op->SourceIndex = InSourceIndex;
			Op->DefaultHoverText = InLabel;
			Op->CurrentHoverText = InLabel;
			Op->Construct();
			return Op;
		}
	};
}

void SNiagaraStatelessEmitterTemplateModules::Construct(const FArguments& InArgs)
{
	ViewModel = InArgs._ViewModel;
	check(ViewModel.IsValid());
	TemplateChangedHandle = ViewModel->OnTemplateChanged().AddSP(this, &SNiagaraStatelessEmitterTemplateModules::RefreshList);

	RefreshList();

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(4.0f, 4.0f)
		[
			SAssignNew(AddModuleButton, SComboButton)
			.OnGetMenuContent(this, &SNiagaraStatelessEmitterTemplateModules::BuildAddModuleMenu)
			.HasDownArrow(true)
			.ButtonContent()
			[
				SNew(STextBlock).Text(LOCTEXT("AddModuleButton", "+ Add Module"))
			]
		]
		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		[
			SAssignNew(ListView, SListView<TSharedPtr<FModuleEntry>>)
			.ListItemsSource(&Entries)
			.SelectionMode(ESelectionMode::Single)
			.OnGenerateRow(this, &SNiagaraStatelessEmitterTemplateModules::OnGenerateRow)
		]
	];
}

SNiagaraStatelessEmitterTemplateModules::~SNiagaraStatelessEmitterTemplateModules()
{
	if (ViewModel.IsValid() && TemplateChangedHandle.IsValid())
	{
		ViewModel->OnTemplateChanged().Remove(TemplateChangedHandle);
	}
}

void SNiagaraStatelessEmitterTemplateModules::RefreshList()
{
	Entries.Reset();
	if (UNiagaraStatelessEmitterTemplate* Template = ViewModel->GetTemplateForEdit())
	{
		TConstArrayView<TObjectPtr<UClass>> Modules = Template->GetModules();
		Entries.Reserve(Modules.Num());
		for (int32 Index = 0; Index < Modules.Num(); ++Index)
		{
			TSharedRef<FModuleEntry> Entry = MakeShared<FModuleEntry>();
			Entry->Index = Index;
			Entry->ModuleClass = Modules[Index];
			Entries.Add(Entry);
		}
	}
	if (ListView.IsValid())
	{
		ListView->RequestListRefresh();
	}
}

TSharedRef<ITableRow> SNiagaraStatelessEmitterTemplateModules::OnGenerateRow(TSharedPtr<FModuleEntry> Entry, const TSharedRef<STableViewBase>& Owner)
{
	using namespace NiagaraStatelessEmitterTemplateModulesPrivate;

	const int32 Index = Entry->Index;

	return
		SNew(STableRow<TSharedPtr<FModuleEntry>>, Owner)
		.OnDragDetected(this, &SNiagaraStatelessEmitterTemplateModules::OnRowDragDetected, Index)
		.OnCanAcceptDrop(this, &SNiagaraStatelessEmitterTemplateModules::OnRowCanAcceptDrop)
		.OnAcceptDrop(this, &SNiagaraStatelessEmitterTemplateModules::OnRowAcceptDrop)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.Padding(8.0f, 4.0f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock).Text(GetModuleDisplayName(Entry->ModuleClass.Get()))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(4.0f, 2.0f, 6.0f, 2.0f)
				.VAlign(VAlign_Center)
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), "SimpleButton")
					.ToolTipText(LOCTEXT("RemoveTip", "Remove module"))
					.OnClicked(this, &SNiagaraStatelessEmitterTemplateModules::Remove, Index)
					.ContentPadding(2.0f)
					[
						SNew(SImage)
						.Image(FAppStyle::Get().GetBrush("Icons.Delete"))
						.ColorAndOpacity(FSlateColor::UseForeground())
					]
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
				.Orientation(Orient_Horizontal)
				.Thickness(1.0f)
				.SeparatorImage(FAppStyle::Get().GetBrush("Menu.Separator"))
			]
		];
}

TSharedRef<SWidget> SNiagaraStatelessEmitterTemplateModules::BuildAddModuleMenu()
{
	using namespace NiagaraStatelessEmitterTemplateModulesPrivate;

	AvailableModules.Reset();
	for (TObjectIterator<UClass> It; It; ++It)
	{
		UClass* Candidate = *It;
		if (!Candidate
			|| !Candidate->IsChildOf(UNiagaraStatelessModule::StaticClass())
			|| Candidate->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists))
		{
			continue;
		}

		int32 Count = 0;
		for (const TSharedPtr<FModuleEntry>& Existing : Entries)
		{
			if (Existing.IsValid() && Existing->ModuleClass.Get() == Candidate)
			{
				++Count;
			}
		}

		TSharedRef<FAvailableModuleEntry> Entry = MakeShared<FAvailableModuleEntry>();
		Entry->ModuleClass = Candidate;
		Entry->DisplayName = GetModuleDisplayName(Candidate);
		Entry->ExistingCount = Count;
		AvailableModules.Add(Entry);
	}
	AvailableModules.Sort([](const TSharedPtr<FAvailableModuleEntry>& A, const TSharedPtr<FAvailableModuleEntry>& B)
	{
		return A->DisplayName.CompareTo(B->DisplayName) < 0;
	});

	AvailableFilter.Reset();
	RefreshAvailableFiltered();

	return
		SNew(SBox)
		.WidthOverride(280.0f)
		.HeightOverride(360.0f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(4.0f, 4.0f, 4.0f, 2.0f)
			[
				SNew(SSearchBox)
				.HintText(LOCTEXT("AddModuleSearchHint", "Search modules..."))
				.OnTextChanged(this, &SNiagaraStatelessEmitterTemplateModules::OnAvailableSearchTextChanged)
			]
			+ SVerticalBox::Slot()
			.FillHeight(1.0f)
			[
				SAssignNew(AvailableListView, SListView<TSharedPtr<FAvailableModuleEntry>>)
				.ListItemsSource(&AvailableModulesFiltered)
				.SelectionMode(ESelectionMode::Single)
				.OnGenerateRow(this, &SNiagaraStatelessEmitterTemplateModules::OnGenerateAvailableRow)
				.OnMouseButtonClick(this, &SNiagaraStatelessEmitterTemplateModules::OnAvailableModuleClicked)
			]
		];
}

void SNiagaraStatelessEmitterTemplateModules::OnAvailableSearchTextChanged(const FText& InText)
{
	AvailableFilter = InText.ToString();
	RefreshAvailableFiltered();
	if (AvailableListView.IsValid())
	{
		AvailableListView->RequestListRefresh();
	}
}

void SNiagaraStatelessEmitterTemplateModules::RefreshAvailableFiltered()
{
	AvailableModulesFiltered.Reset();
	if (AvailableFilter.IsEmpty())
	{
		AvailableModulesFiltered = AvailableModules;
		return;
	}

	AvailableModulesFiltered.Reserve(AvailableModules.Num());
	for (const TSharedPtr<FAvailableModuleEntry>& Entry : AvailableModules)
	{
		if (Entry.IsValid() && Entry->DisplayName.ToString().Contains(AvailableFilter))
		{
			AvailableModulesFiltered.Add(Entry);
		}
	}
}

TSharedRef<ITableRow> SNiagaraStatelessEmitterTemplateModules::OnGenerateAvailableRow(TSharedPtr<FAvailableModuleEntry> Entry, const TSharedRef<STableViewBase>& Owner)
{
	const FText BadgeText = Entry->ExistingCount > 0
		? FText::Format(LOCTEXT("AlreadyAddedFmt", "added: {0}"), FText::AsNumber(Entry->ExistingCount))
		: FText::GetEmpty();

	return
		SNew(STableRow<TSharedPtr<FAvailableModuleEntry>>, Owner)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.Padding(8.0f, 3.0f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock).Text(Entry->DisplayName)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(6.0f, 3.0f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(BadgeText)
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]
		];
}

void SNiagaraStatelessEmitterTemplateModules::OnAvailableModuleClicked(TSharedPtr<FAvailableModuleEntry> Entry)
{
	if (AddModuleButton.IsValid())
	{
		AddModuleButton->SetIsOpen(false);
	}
	if (Entry.IsValid())
	{
		ViewModel->AddModule(Entry->ModuleClass.Get());
	}
}

FReply SNiagaraStatelessEmitterTemplateModules::Remove(int32 Index)
{
	ViewModel->RemoveModuleAt(Index);
	return FReply::Handled();
}

FReply SNiagaraStatelessEmitterTemplateModules::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	if (InKeyEvent.GetKey() == EKeys::Delete && ListView.IsValid())
	{
		TArray<TSharedPtr<FModuleEntry>> Selected = ListView->GetSelectedItems();
		if (Selected.Num() > 0 && Selected[0].IsValid())
		{
			ViewModel->RemoveModuleAt(Selected[0]->Index);
			return FReply::Handled();
		}
	}
	return SCompoundWidget::OnKeyDown(MyGeometry, InKeyEvent);
}

FReply SNiagaraStatelessEmitterTemplateModules::OnRowDragDetected(const FGeometry&, const FPointerEvent& Event, int32 SourceIndex)
{
	using namespace NiagaraStatelessEmitterTemplateModulesPrivate;
	if (!Event.IsMouseButtonDown(EKeys::LeftMouseButton) || !Entries.IsValidIndex(SourceIndex))
	{
		return FReply::Unhandled();
	}
	const FText Label = GetModuleDisplayName(Entries[SourceIndex]->ModuleClass.Get());
	return FReply::Handled().BeginDragDrop(FStatelessModuleDragDropOp::New(SourceIndex, Label));
}

TOptional<EItemDropZone> SNiagaraStatelessEmitterTemplateModules::OnRowCanAcceptDrop(const FDragDropEvent& Event, EItemDropZone Zone, TSharedPtr<FModuleEntry> Target)
{
	using namespace NiagaraStatelessEmitterTemplateModulesPrivate;
	TSharedPtr<FStatelessModuleDragDropOp> Op = Event.GetOperationAs<FStatelessModuleDragDropOp>();
	if (!Op.IsValid() || !Target.IsValid() || Op->SourceIndex == Target->Index)
	{
		return TOptional<EItemDropZone>();
	}
	return Zone == EItemDropZone::OntoItem ? EItemDropZone::BelowItem : Zone;
}

FReply SNiagaraStatelessEmitterTemplateModules::OnRowAcceptDrop(const FDragDropEvent& Event, EItemDropZone Zone, TSharedPtr<FModuleEntry> Target)
{
	using namespace NiagaraStatelessEmitterTemplateModulesPrivate;
	TSharedPtr<FStatelessModuleDragDropOp> Op = Event.GetOperationAs<FStatelessModuleDragDropOp>();
	if (!Op.IsValid() || !Target.IsValid())
	{
		return FReply::Unhandled();
	}

	const int32 Source = Op->SourceIndex;
	int32 Dest = Target->Index + (Zone == EItemDropZone::BelowItem ? 1 : 0);
	if (Source < Dest)
	{
		--Dest;
	}
	ViewModel->MoveModule(Source, Dest);
	return FReply::Handled();
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////// 

void SNiagaraStatelessEmitterTemplateFeatures::Construct(const FArguments& InArgs)
{
	ViewModel = InArgs._ViewModel;
	TemplateChangedHandle = ViewModel->OnTemplateChanged().AddSP(this, &SNiagaraStatelessEmitterTemplateFeatures::OnRebuildWidget);

	WeakAsset = Cast<UNiagaraStatelessEmitterTemplateAsset>(ViewModel->GetSourceTemplate());
	if (UNiagaraStatelessEmitterTemplateAsset* Asset = WeakAsset.Get())
	{
		CompileCompleteHandle = Asset->OnKernelCompilationComplete().AddSP(this, &SNiagaraStatelessEmitterTemplateFeatures::OnRebuildWidget);
	}

	FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	DetailsViewArgs.bHideSelectionTip = true;
	DetailsViewArgs.NotifyHook = ViewModel.Get();
	DetailsViewArgs.bAllowSearch = false;

	TSharedRef<IDetailsView> DetailsView = PropertyEditorModule.CreateDetailView(DetailsViewArgs);
	DetailsView->SetIsPropertyVisibleDelegate(FIsPropertyVisible::CreateLambda(
		[](const FPropertyAndParent& InPropertyAndParent)
		{
			return InPropertyAndParent.Property.GetFName() != FName(TEXT("Modules"));
		}));
	DetailsView->SetObject(ViewModel->GetTemplateForEdit());

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 2.0f)
		[
			DetailsView
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 8.0f, 0.0f, 0.0f)
		[
			SAssignNew(GridPanel, SGridPanel)
		]
	];

	OnRebuildWidget();
}

SNiagaraStatelessEmitterTemplateFeatures::~SNiagaraStatelessEmitterTemplateFeatures()
{
	if (ViewModel.IsValid() && TemplateChangedHandle.IsValid())
	{
		ViewModel->OnTemplateChanged().Remove(TemplateChangedHandle);
	}
	if (UNiagaraStatelessEmitterTemplateAsset* Asset = WeakAsset.Get(); Asset && CompileCompleteHandle.IsValid())
	{
		Asset->OnKernelCompilationComplete().Remove(CompileCompleteHandle);
	}
}

void SNiagaraStatelessEmitterTemplateFeatures::OnRebuildWidget()
{
	GridPanel->ClearChildren();

	const TPair<ENiagaraStatelessFeatureMask, ENiagaraStatelessFeatureMask> FeatureMasks = ViewModel->GetFeatureMaskRange();
	const auto GetEnabledText = [](bool bEnabled) { return bEnabled ? LOCTEXT("Enabled", "Enabled") : LOCTEXT("Disabled", "Disabled"); };

	UNiagaraStatelessEmitterTemplateAsset* Asset = WeakAsset.Get();
	const bool bGpuCompiling = Asset && Asset->IsKernelCompiling();

	UEnum* Enum = StaticEnum<ENiagaraStatelessFeatureMask>();
	int32 iRow = 0;

	// Setup header
	{
		int32 iColumn = 0;
		GridPanel->AddSlot(iColumn++, iRow)
		.Padding(5)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("Feature", "Feature"))
		];
		GridPanel->AddSlot(iColumn++, iRow)
		.Padding(5)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("AllModulesEnabled", "All Modules Enabled"))
		];
		GridPanel->AddSlot(iColumn++, iRow)
		.Padding(5)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("RequriedModulesEnabled", "Required Modules Enabled"))
		];
		++iRow;
	}

	// Generated rows
	for (int32 i = 0; i < Enum->NumEnums() - 1; ++i)		// Note: -1 to skip the implicit MAX field
	{
		if (Enum->HasMetaData(TEXT("Hidden"), i))
		{
			continue;
		}

		int32 iColumn = 0;

		GridPanel->AddSlot(iColumn++, iRow)
		.Padding(5)
		[
			SNew(STextBlock)
			.Text(Enum->GetDisplayNameTextByIndex(i))
		];		

		const int32 EnumValue = (int32)Enum->GetValueByIndex(i);
		const bool bMinEnabled = (int32(FeatureMasks.Key) & EnumValue) != 0;
		const bool bMaxEnabled = (int32(FeatureMasks.Value) & EnumValue) != 0;
		const bool bShowCompiling = bGpuCompiling && EnumValue == (int32)ENiagaraStatelessFeatureMask::ExecuteGPU;
		const FText CellText = bShowCompiling ? LOCTEXT("Compiling", "Compiling...") : FText::GetEmpty();

		GridPanel->AddSlot(iColumn++, iRow)
		.Padding(5)
		[
			SNew(STextBlock)
			.Text(bShowCompiling ? CellText : GetEnabledText(bMinEnabled))
		];

		GridPanel->AddSlot(iColumn++, iRow)
		.Padding(5)
		[
			SNew(STextBlock)
			.Text(bShowCompiling ? CellText : GetEnabledText(bMaxEnabled))
		];

		++iRow;
	}
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////// 

void SNiagaraStatelessEmitterTemplateOutputVariables::Construct(const FArguments& InArgs)
{
	ViewModel = InArgs._ViewModel;
	TemplateChangedHandle = ViewModel->OnTemplateChanged().AddSP(this, &SNiagaraStatelessEmitterTemplateOutputVariables::OnRebuildWidget);

	ChildSlot
	[
		SNew(SScrollBox)
		+SScrollBox::Slot().Padding(5)
		[
			SAssignNew(GridPanel, SGridPanel)
		]
	];

	OnRebuildWidget();
}

SNiagaraStatelessEmitterTemplateOutputVariables::~SNiagaraStatelessEmitterTemplateOutputVariables()
{
	if (ViewModel.IsValid() && TemplateChangedHandle.IsValid())
	{
		ViewModel->OnTemplateChanged().Remove(TemplateChangedHandle);
	}
}

void SNiagaraStatelessEmitterTemplateOutputVariables::OnRebuildWidget()
{
	GridPanel->ClearChildren();

	int32 iRow = 0;
	{
		int32 iColumn = 0;
		GridPanel->AddSlot(iColumn++, iRow)
		.Padding(5)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("Variable", "Variable"))
		];
		GridPanel->AddSlot(iColumn++, iRow)
		.Padding(5)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("Implicit", "Implicit"))
		];
		GridPanel->AddSlot(iColumn++, iRow)
		.Padding(5)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("Module", "Module"))
		];
		GridPanel->AddSlot(iColumn++, iRow)
		.Padding(5)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("GPU", "GPU"))
		];
	}
	++iRow;

	const FText TextTrue = LOCTEXT("True", "True");
	const FText TextFalse = LOCTEXT("False", "False");

	for (const FNiagaraStatelessEmitterTemplateViewModel::FOutputVariable& OutputVariable : ViewModel->GetOututputVariables())
	{
		int32 iColumn = 0;

		GridPanel->AddSlot(iColumn++, iRow)
		[
			FNiagaraParameterUtilities::GetParameterWidget(FNiagaraVariable(OutputVariable.Variable), true, false)
		];
		GridPanel->AddSlot(iColumn++, iRow)
		[
			SNew(STextBlock).Text(OutputVariable.bIsImplicit ? TextTrue : TextFalse)
		];
		GridPanel->AddSlot(iColumn++, iRow)
		[
			SNew(STextBlock).Text(OutputVariable.bIsModule ? TextTrue : TextFalse)
		];
		GridPanel->AddSlot(iColumn++, iRow)
		[
			SNew(STextBlock).Text(OutputVariable.bIsShader ? TextTrue : TextFalse)
		];
		++iRow;
	}
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////// 

void SNiagaraStatelessEmitterTemplateCodeView::Construct(const FArguments& InArgs)
{
	ViewModel = InArgs._ViewModel;
	TemplateChangedHandle = ViewModel->OnTemplateChanged().AddSP(this, &SNiagaraStatelessEmitterTemplateCodeView::OnRebuildWidget);

	SyntaxHighlighter = FNiagaraHLSLSyntaxHighlighter::Create();

	ChildSlot
	[
		SNew(SVerticalBox)
		+SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SHorizontalBox)
			+SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SButton)
				.Text(LOCTEXT("CopyToClipboard", "Copy To Clipboard"))
				.OnPressed(this, &SNiagaraStatelessEmitterTemplateCodeView::OnCopyToClipboard)
			]
		]
		+ SVerticalBox::Slot()
		.FillHeight(1)
		[
			SNew(SScrollBox)
			+SScrollBox::Slot().Padding(5)
			[
				SNew(SMultiLineEditableText)
				.Text(this, &SNiagaraStatelessEmitterTemplateCodeView::GetHlslText)
				.TextStyle(FAppStyle::Get(), "MessageLog")
				.IsReadOnly(true)
				.Marshaller(SyntaxHighlighter)
			]
		]
	];

	OnRebuildWidget();
}

SNiagaraStatelessEmitterTemplateCodeView::~SNiagaraStatelessEmitterTemplateCodeView()
{
	if (ViewModel.IsValid() && TemplateChangedHandle.IsValid())
	{
		ViewModel->OnTemplateChanged().Remove(TemplateChangedHandle);
	}
}

void SNiagaraStatelessEmitterTemplateCodeView::OnRebuildWidget()
{
	HlslAsString = ViewModel->GenerateComputeTemplateHLSL();
	HlslAsText = FText::FromString(HlslAsString);
}

FText SNiagaraStatelessEmitterTemplateCodeView::GetHlslText() const
{
	return HlslAsText;
}

void SNiagaraStatelessEmitterTemplateCodeView::OnCopyToClipboard()
{
	FPlatformApplicationMisc::ClipboardCopy(*HlslAsString);
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////

namespace NiagaraStatelessEmitterTemplateCompilationResultsPrivate
{
	FSlateColor GetMessageColor(FComputeKernelCompileMessage::EMessageType Type)
	{
		switch (Type)
		{
		case FComputeKernelCompileMessage::EMessageType::Error:		return FSlateColor(FLinearColor(1.0f, 0.35f, 0.35f));
		case FComputeKernelCompileMessage::EMessageType::Warning:	return FSlateColor(FLinearColor(1.0f, 0.85f, 0.3f));
		case FComputeKernelCompileMessage::EMessageType::Info:		return FSlateColor::UseForeground();
		default:													return FSlateColor::UseSubduedForeground();
		}
	}

	FText GetMessagePrefix(FComputeKernelCompileMessage::EMessageType Type)
	{
		switch (Type)
		{
		case FComputeKernelCompileMessage::EMessageType::Error:		return LOCTEXT("CompileMsgError",   "Error  ");
		case FComputeKernelCompileMessage::EMessageType::Warning:	return LOCTEXT("CompileMsgWarning", "Warning");
		case FComputeKernelCompileMessage::EMessageType::Info:		return LOCTEXT("CompileMsgInfo",    "Info   ");
		default:													return LOCTEXT("CompileMsgNone",    "       ");
		}
	}

	const FTextBlockStyle& GetMessageTextStyle(FComputeKernelCompileMessage::EMessageType Type)
	{
		auto Make = [](FComputeKernelCompileMessage::EMessageType MsgType)
		{
			FTextBlockStyle Style = FCoreStyle::Get().GetWidgetStyle<FTextBlockStyle>("NormalText");
			Style.SetFont(FCoreStyle::GetDefaultFontStyle("Mono", 9));
			Style.SetColorAndOpacity(GetMessageColor(MsgType));
			return Style;
		};
		static const FTextBlockStyle ErrorStyle   = Make(FComputeKernelCompileMessage::EMessageType::Error);
		static const FTextBlockStyle WarningStyle = Make(FComputeKernelCompileMessage::EMessageType::Warning);
		static const FTextBlockStyle InfoStyle    = Make(FComputeKernelCompileMessage::EMessageType::Info);
		switch (Type)
		{
		case FComputeKernelCompileMessage::EMessageType::Error:   return ErrorStyle;
		case FComputeKernelCompileMessage::EMessageType::Warning: return WarningStyle;
		default:                                                  return InfoStyle;
		}
	}
}

void SNiagaraStatelessEmitterTemplateCompilationResults::Construct(const FArguments& InArgs)
{
	ViewModel = InArgs._ViewModel;

	if (UNiagaraStatelessEmitterTemplateAsset* Asset = Cast<UNiagaraStatelessEmitterTemplateAsset>(ViewModel->GetSourceTemplate()))
	{
		CompilationCompleteHandle = Asset->OnKernelCompilationComplete().AddSP(this, &SNiagaraStatelessEmitterTemplateCompilationResults::RefreshMessages);
	}

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.0f, 4.0f)
		[
			SNew(STextBlock)
			.Text(this, &SNiagaraStatelessEmitterTemplateCompilationResults::GetStatusText)
		]
		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		[
			SAssignNew(ListView, SListView<TSharedPtr<FComputeKernelCompileMessage>>)
			.ListItemsSource(&Messages)
			.OnGenerateRow(this, &SNiagaraStatelessEmitterTemplateCompilationResults::OnGenerateRow)
			.SelectionMode(ESelectionMode::None)
		]
	];

	RefreshMessages();
}

SNiagaraStatelessEmitterTemplateCompilationResults::~SNiagaraStatelessEmitterTemplateCompilationResults()
{
	if (CompilationCompleteHandle.IsValid() && ViewModel.IsValid())
	{
		if (UNiagaraStatelessEmitterTemplateAsset* Asset = Cast<UNiagaraStatelessEmitterTemplateAsset>(ViewModel->GetSourceTemplate()))
		{
			Asset->OnKernelCompilationComplete().Remove(CompilationCompleteHandle);
		}
	}
}

void SNiagaraStatelessEmitterTemplateCompilationResults::RefreshMessages()
{
	Messages.Reset();

	UNiagaraStatelessEmitterTemplateAsset* Asset = ViewModel.IsValid() ? Cast<UNiagaraStatelessEmitterTemplateAsset>(ViewModel->GetSourceTemplate()) : nullptr;
	const FComputeKernelCompileResults* Results = Asset ? Asset->GetCompilationResults() : nullptr;
	if (Results)
	{
		Messages.Reserve(Results->Messages.Num());
		for (const FComputeKernelCompileMessage& Message : Results->Messages)
		{
			Messages.Add(MakeShared<FComputeKernelCompileMessage>(Message));
		}
	}

	if (ListView.IsValid())
	{
		ListView->RequestListRefresh();
	}
}

TSharedRef<ITableRow> SNiagaraStatelessEmitterTemplateCompilationResults::OnGenerateRow(TSharedPtr<FComputeKernelCompileMessage> Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	using namespace NiagaraStatelessEmitterTemplateCompilationResultsPrivate;

	const FSlateColor Color = GetMessageColor(Item->Type);
	const FTextBlockStyle& MessageStyle = GetMessageTextStyle(Item->Type);

	return
		SNew(STableRow<TSharedPtr<FComputeKernelCompileMessage>>, OwnerTable)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(4.0f, 2.0f)
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Mono", 9))
				.ColorAndOpacity(Color)
				.Text(GetMessagePrefix(Item->Type))
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.Padding(4.0f, 2.0f)
			[
				SNew(SMultiLineEditableText)
				.TextStyle(&MessageStyle)
				.Text(FText::FromString(Item->Text))
				.AutoWrapText(true)
				.IsReadOnly(true)
				.AllowMultiLine(true)
				.SelectAllTextWhenFocused(false)
			]
		];
}

FText SNiagaraStatelessEmitterTemplateCompilationResults::GetStatusText() const
{
	int32 NumErrors = 0;
	int32 NumWarnings = 0;
	for (const TSharedPtr<FComputeKernelCompileMessage>& Message : Messages)
	{
		switch (Message->Type)
		{
		case FComputeKernelCompileMessage::EMessageType::Error:		++NumErrors; break;
		case FComputeKernelCompileMessage::EMessageType::Warning:	++NumWarnings; break;
		default: break;
		}
	}

	return FText::Format(
		LOCTEXT("CompileStatusFmt", "{0} error(s), {1} warning(s), {2} message(s)"),
		NumErrors, NumWarnings, Messages.Num());
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////

void SNiagaraStatelessEmitterTemplateShaderMetrics::Construct(const FArguments& InArgs)
{
	ViewModel = InArgs._ViewModel;
	TemplateChangedHandle = ViewModel->OnTemplateChanged().AddSP(this, &SNiagaraStatelessEmitterTemplateShaderMetrics::Rebuild);

	WeakAsset = Cast<UNiagaraStatelessEmitterTemplateAsset>(ViewModel->GetSourceTemplate());
	if (UNiagaraStatelessEmitterTemplateAsset* Asset = WeakAsset.Get())
	{
		CompileCompleteHandle = Asset->OnKernelCompilationComplete().AddSP(this, &SNiagaraStatelessEmitterTemplateShaderMetrics::Rebuild);
	}

	ChildSlot
	[
		SNew(SScrollBox)
		+ SScrollBox::Slot()
		.Padding(5)
		[
			SAssignNew(GridPanel, SGridPanel)
		]
	];

	Rebuild();
}

SNiagaraStatelessEmitterTemplateShaderMetrics::~SNiagaraStatelessEmitterTemplateShaderMetrics()
{
	if (ViewModel.IsValid() && TemplateChangedHandle.IsValid())
	{
		ViewModel->OnTemplateChanged().Remove(TemplateChangedHandle);
	}
	if (UNiagaraStatelessEmitterTemplateAsset* Asset = WeakAsset.Get(); Asset && CompileCompleteHandle.IsValid())
	{
		Asset->OnKernelCompilationComplete().Remove(CompileCompleteHandle);
	}
}

void SNiagaraStatelessEmitterTemplateShaderMetrics::Rebuild()
{
	GridPanel->ClearChildren();

	UNiagaraStatelessEmitterTemplateAsset* Asset = WeakAsset.Get();

	const auto AddRow = [&](int32 Row, const FText& Label, const FText& Value)
	{
		GridPanel->AddSlot(0, Row).Padding(5, 2)
		[
			SNew(STextBlock)
			.Text(Label)
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
		];
		GridPanel->AddSlot(1, Row).Padding(5, 2)
		[
			SNew(STextBlock).Text(Value)
		];
	};

	const FText Dash = LOCTEXT("MetricsDash", "—");
	FText Status = LOCTEXT("MetricsStatusNoAsset", "No asset");
	FText Instructions = Dash;
	FText Samplers = Dash;
	FText CodeSize = Dash;

	if (Asset)
	{
		if (Asset->IsKernelCompiling())
		{
			Status = LOCTEXT("MetricsStatusCompiling", "Compiling...");
		}
		else
		{
			const TShaderRef<FComputeKernelShader> Shader = Asset->GetKernelShader();
			if (Shader.IsValid())
			{
				Status = LOCTEXT("MetricsStatusReady", "Ready");
#if WITH_EDITORONLY_DATA
				Instructions = FText::AsNumber(Shader->GetNumInstructions());
				Samplers = FText::AsNumber(Shader->GetNumTextureSamplers());
				CodeSize = FText::AsMemory(Shader->GetCodeSize());
#endif
			}
			else
			{
				Status = LOCTEXT("MetricsStatusNoShader", "No shader (disabled or failed)");
			}
		}
	}

	int32 Row = 0;
	AddRow(Row++, LOCTEXT("MetricsStatus",       "Status"),           Status);
	AddRow(Row++, LOCTEXT("MetricsInstructions", "Instructions"),     Instructions);
	AddRow(Row++, LOCTEXT("MetricsSamplers",     "Texture samplers"), Samplers);
	AddRow(Row++, LOCTEXT("MetricsCodeSize",     "Code size"),        CodeSize);
}

#undef LOCTEXT_NAMESPACE
