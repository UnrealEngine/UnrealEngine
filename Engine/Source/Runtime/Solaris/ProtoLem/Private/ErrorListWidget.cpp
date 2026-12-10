// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ErrorListWidget.h"
#include "VplStyle.h"
#include "Widgets/Colors/SColorBlock.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"
#include "Logging/LogMacros.h"
#include "ULangUEUtils.h"

#define LOCTEXT_NAMESPACE "ProtoLem"

typedef TSharedPtr<FErrorItem> FErrorItemPtr;
typedef SListView<FErrorItemPtr> FErrorList;

namespace ErrorList
{
	const FName ColumnNameId(         TEXT("Id"));
	const FName ColumnNameDescription(TEXT("Description"));
	const FName ColumnNameWhere(      TEXT("Where"));
};


//---------------------------------------------------------------------------------------
class SErrorListWidget final : public SCompoundWidget, public IErrorListWidget
{
public:
// Nested types

    //------------------------------------------
	class SCell
	  : public SMultiColumnTableRow<FErrorItemPtr>
	  {
	  public:
		FErrorItemPtr ErrorItem;

		SLATE_BEGIN_ARGS(SCell) { }
		SLATE_END_ARGS()

		void Construct(const FArguments& Args, const TSharedRef<STableViewBase>& InOwnerTable, FErrorItemPtr InErrorItem);
		virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& InColumnName) override;
	};

// Public data

	// Source info for error list
	TArray<FErrorItemPtr> Errors;
	
	// Holds the list view for filtered errors
	TSharedPtr<FErrorList> ErrorListView;

	TSharedPtr<STextBlock> StatusText;

// Public methods

	SLATE_BEGIN_ARGS(SErrorListWidget) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& Args, const uLang::TSRef<uLang::CDiagnostics>& InDiagnostics, FOnErrorListWidgetSelected InOnSelected, float InBackgroundAlpha);

	//~ Begin SErrorListWidget interface
	TSharedRef<SWidget> AsWidget() override { return SharedThis(this); }
	bool HasErrors() const override { return Errors.Num() > 0; }
	const TArray<TSharedPtr<FErrorItem>>& AccessErrorItems() const override { return Errors; }
	void SetDiagnostics(const uLang::TSRef<uLang::CDiagnostics>& InDiagnostics) override;
	void SelectUsingId(const Verse::Vst::TNodeRef<Verse::Vst::Node>& VstNode) const override;
	void AddErrorItems(const TArray<FErrorItemPtr>& ErrorItems) override;
	void LogEditErrors(const uLang::TSRef<uLang::CDiagnostics>& InDiagnostics) override;
	int32_t FindErrorItemIndexByVstNode(const Verse::Vst::TNodeRef<Verse::Vst::Node>& Vst) const override;
	//~ End SErrorListWidget interface

	void RefreshList();
};  // SErrorListWidget


//=======================================================================================
// SErrorListWidget::SCell Methods
//=======================================================================================

//---------------------------------------------------------------------------------------
void SErrorListWidget::SCell::Construct(const FArguments& Args, const TSharedRef<STableViewBase>& InOwnerTable, FErrorItemPtr InErrorItem)
{
	ErrorItem = InErrorItem;

	SMultiColumnTableRow<FErrorItemPtr>::Construct(FSuperRowType::FArguments(), InOwnerTable);
}

//---------------------------------------------------------------------------------------
TSharedRef<SWidget> SErrorListWidget::SCell::GenerateWidgetForColumn(const FName& InColumnName)
{
	const float MarginHoriz = 4.0f;
	const float MarginVert  = 4.0f;

	if (InColumnName == ErrorList::ColumnNameId)
	{
		int16_t Id = static_cast<int16_t>(uLang::EDiagnostic::Ok);

		if (ErrorItem->Type == FErrorType::VstNodeError)
		{
			Id = ErrorItem->VstNodeError.Id;
		}
		else if (ErrorItem->Type == FErrorType::Glitch && ErrorItem->Glitch.IsValid())
		{
			Id = static_cast<int16_t>(ErrorItem->Glitch->_Result._Id);
		}

		return SNew(SBox)
			.Padding(FMargin(MarginHoriz, MarginVert))
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Font(VplStyle().CodeFont)
				.Text(FText::FromString(FString::Format(TEXT("vErr{0}"), {Id})))
			];
	}
	else if (InColumnName == ErrorList::ColumnNameDescription)
	{
		uLang::CUTF8String Description = "";
		if (ErrorItem->Type == FErrorType::VstNodeError)
		{
			Description = ErrorItem->VstNodeError.Message;
		}
		else if (ErrorItem->Type == FErrorType::Glitch)
		{
			Description = ErrorItem->Glitch->_Result._Message;
		}

		if (ErrorItem->Category == FErrorCategory::EditError)
		{
			Description = uLang::CUTF8StringBuilder("(Error during edit) ").Append(Description).MoveToString();
		}

		return SNew(SBox)
			.Padding(FMargin(MarginHoriz, MarginVert))
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				//.ColorAndOpacity(this, &SSkErrorListRow::handle_text_color_and_opacity)
				.Font(VplStyle().CodeFont)
				.AutoWrapText(true)
				.Text(FText::FromString(FULangConversionUtils::ULangStrToFString(Description)))
			];
	}
	else if (InColumnName == ErrorList::ColumnNameWhere)
	{
		uLang::STextPosition ErrorPos;
		FString Path;
		FString FileName;

		if (ErrorItem->Type == FErrorType::VstNodeError && ErrorItem->VstNodeError.Node.IsValid())
		{
			ErrorPos = ErrorItem->VstNodeError.Node->Whence().GetBegin();
			Path = FULangConversionUtils::ULangStrToFString(ErrorItem->VstNodeError.Node->GetSnippetPath());
		}
		else if (ErrorItem->Type == FErrorType::Glitch && ErrorItem->Glitch.IsValid())
		{
			ErrorPos = ErrorItem->Glitch->_Locus._Range.GetEnd();
			Path = FULangConversionUtils::ULangStrToFString(ErrorItem->Glitch->_Locus._SnippetPath);
		}

		FString ErrorPosStr;

		if (ErrorPos.IsValid() && !Path.IsEmpty())
		{
			FileName = FPaths::GetCleanFilename(Path);
			ErrorPosStr = FString::Format(TEXT("{0}, {1}, {2}"), { ErrorPos._Row, ErrorPos._Column, FileName });
		}
		else
		{
			ErrorPosStr = TEXT("---");
		}

		return SNew(SBox)
			.Padding(FMargin(MarginHoriz, MarginVert))
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Font(VplStyle().CodeFont)
				.Text(FText::FromString(ErrorPosStr))
			];
	}

	// Default
	return SNew(SBox)
		.Padding(FMargin(MarginHoriz, MarginVert))
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(FText::FromName(InColumnName))
		];
}


//=======================================================================================
// SErrorListWidget Methods
//=======================================================================================

//---------------------------------------------------------------------------------------
void SErrorListWidget::Construct(const FArguments& Args, const uLang::TSRef<uLang::CDiagnostics>& InDiagnostics, FOnErrorListWidgetSelected InOnSelected, float InBackgroundAlpha)
{
	const uLang::TSRefArray<uLang::SGlitch>& InGlitches = InDiagnostics->GetGlitches();
	Errors.Reserve(InGlitches.Num());
	for (const uLang::TSRef<uLang::SGlitch>& Glitch : InGlitches)
	{
		Errors.Add(MakeShared<FErrorItem>(Glitch));
	}

	ChildSlot
	[
		SNew(SBorder)
			.Padding(0)
		[
			SNew(SOverlay)
			+ SOverlay::Slot()
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
					.AutoHeight()
				[
					SAssignNew(StatusText, STextBlock)
						.Margin(FMargin(6.0f, 3.0f, 2.0f, 0.0f))  // Left, Top, Right, Bottom
						.Font(VplStyle().CodeFontLarge)
						.ShadowOffset(FVector2D(2.5f, 2.5f))
				]
				+ SVerticalBox::Slot()
				[
					// Error List
					SAssignNew(ErrorListView, FErrorList)
						.ListItemsSource(&Errors)

						.OnGenerateRow_Lambda([](FErrorItemPtr InItem, const TSharedRef<STableViewBase>& InOwnerTable)
						{
							return SNew(SCell, InOwnerTable, InItem);
						})

						.OnSelectionChanged_Lambda([InOnSelected](FErrorItemPtr InItem, ESelectInfo::Type SelectInfo)
						{
							if ((SelectInfo != ESelectInfo::Direct) && InItem.IsValid())
							{
								uLang::CUTF8String Path;
								Verse::Vst::TNodePtr<Verse::Vst::Node> VstNodePtr;
								if (InItem->Type == FErrorType::VstNodeError && InItem->VstNodeError.Node.IsValid())
								{
									VstNodePtr = InItem->VstNodeError.Node;
									Path = InItem->VstNodeError.Node->GetSnippetPath();
								}
								else if (InItem->Type == FErrorType::Glitch && InItem->Glitch.IsValid())
								{
									VstNodePtr = InItem->Glitch->_Locus._VstIdentifier;
									Path = InItem->Glitch->_Locus._SnippetPath;
								}

								if (InOnSelected.IsBound() && !Path.IsEmpty())
								{
									InOnSelected.Execute(Path, VstNodePtr);
								}
							}
						})

						.HeaderRow
						(
							SNew(SHeaderRow)
							+ SHeaderRow::Column(ErrorList::ColumnNameId)
								.DefaultLabel(LOCTEXT("ErrorId", "Id"))
								.DefaultTooltip(LOCTEXT("ErrorIdTip", "Id for this kind of issue"))
								.ManualWidth(62.0f)
							+ SHeaderRow::Column(ErrorList::ColumnNameDescription)
								.DefaultLabel(LOCTEXT("ErrorDescription", "Description"))
								.DefaultTooltip(LOCTEXT("ErrorDescriptionTip", "Issue description"))
							+ SHeaderRow::Column(ErrorList::ColumnNameWhere)
								.DefaultLabel(LOCTEXT("ErrorWhere", "Where"))
								.DefaultTooltip(LOCTEXT("ErrorWhereTip", "Line number where issue occurred"))
								.FillWidth(.3f)
						)
				]
			]
		]
	];

}

//---------------------------------------------------------------------------------------
void SErrorListWidget::SetDiagnostics(const uLang::TSRef<uLang::CDiagnostics>& InDiagnostics)
{
	Errors.Empty();

	const uLang::TSRefArray<uLang::SGlitch>& InGlitches = InDiagnostics->GetGlitches();
	Errors.Reserve(InGlitches.Num());
	for (const uLang::TSRef<uLang::SGlitch>& Glitch : InGlitches)
	{
		Errors.Add(MakeShared<FErrorItem>(Glitch));
	}
	RefreshList();
}

//---------------------------------------------------------------------------------------
void SErrorListWidget::SelectUsingId(const Verse::Vst::TNodeRef<Verse::Vst::Node>& VstNode) const
{
	const FErrorItemPtr* FoundItem =
		Errors.FindByPredicate([&VstNode](FErrorItemPtr Item) -> bool 
			{ 
				if (Item->Type == FErrorType::VstNodeError && Item->VstNodeError.Node.IsValid())
				{
					return Item->VstNodeError.Node == VstNode;
				}
				else if (Item->Type == FErrorType::Glitch && Item->Glitch.IsValid())
				{
					return Item->Glitch->_Locus._VstIdentifier == VstNode;
				}
				return false; 
			});

	if (FoundItem == nullptr)
	{
		ErrorListView->ClearSelection();
		return;
	}

	ErrorListView->SetSelection(*FoundItem);
	ErrorListView->RequestScrollIntoView(*FoundItem);
}

//---------------------------------------------------------------------------------------
void SErrorListWidget::AddErrorItems(const TArray<FErrorItemPtr>& ErrorItems)
{
	for (FErrorItemPtr Error : ErrorItems)
	{
		Errors.Insert(Error, 0); //append to front of array so on regeneration they are at top of list
	}
	RefreshList();
}

//---------------------------------------------------------------------------------------
void SErrorListWidget::LogEditErrors(const uLang::TSRef<uLang::CDiagnostics>& InDiagnostics)
{
	const uLang::TSRefArray<uLang::SGlitch>& InGlitches = InDiagnostics->GetGlitches();
	for (const uLang::TSRef<uLang::SGlitch>& Glitch : InGlitches)
	{
		FErrorItemPtr ErrorItem = MakeShared<FErrorItem>(Glitch);
		ErrorItem->Category = FErrorCategory::EditError;
		Errors.Insert(ErrorItem, 0);
	}
	RefreshList();
}

//---------------------------------------------------------------------------------------
int32_t SErrorListWidget::FindErrorItemIndexByVstNode(const Verse::Vst::TNodeRef<Verse::Vst::Node>& Vst) const
{
	int Index = 0;
	for (const FErrorItemPtr& ErrorItem : Errors)
	{
		if (ErrorItem->Type == FErrorType::VstNodeError && ErrorItem->VstNodeError.Node.IsValid() && ErrorItem->VstNodeError.Node == Vst)
		{
			return Index;
		}
		else if (ErrorItem->Type == FErrorType::Glitch && ErrorItem->Glitch.IsValid())
		{
			if (Vst.Get() == ErrorItem->Glitch->_Locus._VstIdentifier.Get())
			{
				return Index;
			}
		}
		Index++;
	}
	return INDEX_NONE;
}

//---------------------------------------------------------------------------------------
void SErrorListWidget::RefreshList()
{
	StatusText->SetText(Errors.Num() == 1
		? LOCTEXT("1Error", "1 Error")
		: FText::Format(LOCTEXT("NErrors", "{0} Errors"), FText::AsNumber(Errors.Num())));

	ErrorListView->RequestListRefresh();

	SetVisibility(HasErrors() ? EVisibility::Visible : EVisibility::Collapsed);
}

//=======================================================================================
// IErrorListWidget Methods
//=======================================================================================

//---------------------------------------------------------------------------------------
TSharedRef<IErrorListWidget> IErrorListWidget::CreateNew(const uLang::TSRef<uLang::CDiagnostics>& InDiagnostics, FOnErrorListWidgetSelected InOnSelected, float InBackgroundAlpha)
{
	return SNew(SErrorListWidget, InDiagnostics, InOnSelected, InBackgroundAlpha);
}


#undef LOCTEXT_NAMESPACE
