// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

//VisualVerse
#include "SVplHost.h"
#include "Fonts/CompositeFont.h"
#include "Fonts/SlateFontInfo.h"
#include "Framework/Views/ITypedTableView.h"
#include "Framework/Commands/Commands.h"
#include "IVplIde.h" // for IVplIde
#include "SVplWidget.h"
#include "Logging/LogMacros.h"
#include "Types/SlateEnums.h"
#include "VplModel.h"
#include "VplStyle.h"
#include "TileMenuSource.h"
#include "VplUtil.h"
#include "VplViewPolicies.h"
#include "VplHostPolicies.h"
#include "VerseAssist.h"
#include "uLang/Syntax/VstPrint.h"
#include "ErrorListWidget.h"

//Widgets
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScrollBar.h"
#include "Widgets/SBoxPanel.h" // for SVerticalBox, SHorizontalBox, etc.
#include "Widgets/Layout/SBox.h"
#include "Widgets/SOverlay.h"
#include "SVplWidget.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Text/STextBlock.h"
#include "ErrorListWidget.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Layout/SDPIScaler.h"
#include "Widgets/Layout/SMissingWidget.h"
#include "Framework/SlateDelegates.h" // for FOnTextChanged
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STileView.h"

//uLang
#include "ULangUEUtils.h"

//Framework
#include "Framework/Application/SlateApplication.h"
#include "Framework/SlateDelegates.h" // for FOnTextChanged
#include "GenericPlatform/GenericPlatformInput.h"

//Misc
#include "Templates/SharedPointer.h"

#define LOCTEXT_NAMESPACE "ProtoLem"
DEFINE_LOG_CATEGORY_STATIC(ProtoLem, Verbose, All);

/// This describes a single filter that can be applied in the New Tile Menu (NTM) view.
struct SFilterData
{
	uLang::CUTF8String FilterName;
	uLang::VerseAssist::ESearchFilters Filters;
};

FNavigationReply SNewTileMenuEditableTextBox::OnNavigation(const FGeometry& MyGeometry, const FNavigationEvent& InNavigationEvent)
{		
	if (InnerVplWidget && InnerVplWidget->RequestNav(InNavigationEvent))
	{
		return FNavigationReply::Stop();
	}		

	return FNavigationReply::Escape();
}

FReply SNewTileMenuEditableTextBox::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	if (InKeyEvent.GetKey() == EKeys::Gamepad_LeftThumbstick)
	{
		FKeyEvent Key(EKeys::Gamepad_FaceButton_Bottom, FModifierKeysState(), 0,false,0, 0 );
		SMultiLineEditableTextBox::OnKeyDown(MyGeometry, Key);
	}
	else if (InnerVplWidget && InnerVplWidget->RequestNav(InKeyEvent))
	{
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

/// The available commands for the Visual Verse host.
class SVplHostUICommands final : public TCommands<SVplHostUICommands>
{
public:
	SVplHostUICommands() : TCommands<SVplHostUICommands>(TEXT("VVHostCommands"), NSLOCTEXT("VVHostCommands", "Visual Verse Commands", "Visual Verse Host Commands"), NAME_None, FCoreStyle::Get().GetStyleSetName())
	{}

	virtual void RegisterCommands() override
	{
		UI_COMMAND(Command_CloseTileMenu, "CloseTileMenu", "Closes the current tile menu and commits any changes.", EUserInterfaceActionType::Button, FInputChord(EKeys::Escape), FInputChord(EKeys::Gamepad_FaceButton_Right));

		this->Commands.Add(Command_CloseTileMenu);
	}

	friend class SVplHost;

private:
	TArray<TSharedPtr<FUICommandInfo>> Commands;
	TSharedPtr<FUICommandInfo> Command_CloseTileMenu;
};

class SVplHost final : public SCompoundWidget, public IVplHost
{
public:
	SLATE_BEGIN_ARGS(SVplHost)
	{
		_bEnableSearchBar = false;
	}
		SLATE_ARGUMENT(TOptional<TSharedPtr<IVplTileMenuPolicy>>, TileMenuPolicy)
		SLATE_ARGUMENT(bool, bEnableSearchBar)
		SLATE_EVENT(FOnTextChanged, OnSearchTextChanged)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args, TSharedRef<Verse::CVplModel> VplModel, const TSharedRef<IVplIde>& DevEnvironment, const FVplWidgetSchemaConfig& ViewConfig);

	bool SetModel(const Verse::CVplModel& VplModel)
	{
		const bool bSet = this->InnerVplWidget->SetModel(MakeShared<Verse::CVplModel>(VplModel));
		return bSet;
	}

	//~ Begin IVplHost interface
	virtual TSharedRef<SWidget> AsWidget() override
	{
		return SharedThis(this);
	}

	virtual TSharedPtr<IVplWidget> GetVplWidget() override
	{
		return InnerVplWidget;
	}

	virtual FReply FocusSearchBox() override
	{
		if (OuterHost.IsValid())
		{
			FReply Reply = FReply::Handled();
			Reply.SetUserFocus(TextBox->AsShared(), EFocusCause::SetDirectly);
			FSlateApplication::Get().SetKeyboardFocus(TextBox);
			return Reply;
		}
		return FReply::Handled();
	}

	virtual void ToggleInFileSearch(const TSharedPtr<Verse::FTile>& Context, bool bInterlineSelection) override
	{
		if (SearchBox->GetVisibility() == EVisibility::Collapsed)
		{
			SearchBox->SetVisibility(EVisibility::SelfHitTestInvisible);
			if (Context.IsValid() && !bInterlineSelection)
			{
				SearchBox->SetText(FText::FromString(FULangConversionUtils::ULangStrToFString(Verse::PrettyPrintVst(Context->GetVstNode()))));
			}
			else if (Searches.Num() > 0)
			{
				SearchBox->SetText(Searches.Last());
			}
			TWeakPtr<SVplHost> LocalWeakThis = SharedThis(this);
			TWeakPtr<FActiveTimerHandle> DelayForRender = RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateLambda([LocalWeakThis](double InCurrentTime, float InDeltaTime)
				{
					if (LocalWeakThis.IsValid())
					{
						LocalWeakThis.Pin()->SearchBox->SelectAllText();
					}
					return EActiveTimerReturnType::Stop;
				}));
			FSlateApplication::Get().SetKeyboardFocus(SearchBox);
		}
		else
		{
			FText SearchText = SearchBox->GetText();
			if (SearchText.ToString().Len() > 0 && (Searches.Num() == 0 || Searches.Last().CompareTo(SearchBox->GetText()) != 0))
			{
				Searches.Add(SearchText);
			}

			FSlateApplication::Get().SetKeyboardFocus(InnerVplWidget->AsWidget());
			SearchBox->SetVisibility(EVisibility::Collapsed);
			//LastSearchText = SearchBox->GetText();
			SearchBox->SetText(FText());
		}
	}

	virtual bool RefreshDataSource() override
	{
		//OuterHost
		return true;
	}

	virtual TSharedPtr<IVplHost> GetOuterHost() override;
	virtual TSharedPtr<IVplHost> GetNTM() override;	
	virtual FVplCursorLocation* GetCursorLoc() override { return InnerVplWidget->GetCursorLoc(); }

	// AnimateOut new tile menu -- WIP
	//EActiveTimerReturnType AnimateOut(double InCurrentTime, float InDeltaTime, double StartTime, float len)
	//{
	//	if (InCurrentTime > StartTime + len)
	//	{
	//
	//		return EActiveTimerReturnType::Stop;
	//	}
	//	const float endtime = StartTime + len;
	//	float t = 1.0f - FMath::Clamp((float)((endtime - InCurrentTime) / len), 0.0f, 1.0f);
	//	t = FMath::Pow(t, 3);
	//	TileMenuSlot->GetWidget()->SetRenderTransform(FSlateRenderTransform(FScale2D(1.0f, 1.0f), FVector2D(FMath::Lerp(0.0f, 800.0f, t), 0.0f)));
	//
	//	return EActiveTimerReturnType::Continue;
	//}

	virtual bool RequestNav(Verse::Vst::TNodePtr<Verse::Vst::Node> VstNode) override;
	virtual bool RequestNav(Verse::Vst::TNodeRef<Verse::Vst::Node> VstNode) override;
	virtual bool RequestNav(int32 LineNumber) override;

	virtual void SetOnCursorChanged(FOnTileCursorChanged TileCursorChangedHandler) override
	{
		InnerVplWidget->SetOnTileCursorChangedDelayed(TileCursorChangedHandler);
	}

	virtual void SetSave(FOnSave SaveHandler) override
	{
		InnerVplWidget->SetSave(SaveHandler);
	}

	virtual void SetLoad(FOnLoad LoadHandler) override
	{
		InnerVplWidget->SetLoad(LoadHandler);
	}

	virtual void SetGoToDef(FOnGoToDef GoToDefHandler) override
	{
		InnerVplWidget->SetGoToDef(GoToDefHandler);
	}

	void SetGetErrorWidget(FOnGetErrorWidget OnGetErrorWidgetHandler) override
	{
		InnerVplWidget->SetGetErrorWidget(OnGetErrorWidgetHandler);
	}

	virtual bool IsTileMenuRequested() const override
	{
		return TileMenuRequested;
	}

	virtual void SetActiveTileMenuFilters(const uLang::VerseAssist::ESearchFilters Filters) override
	{
		this->ActiveFilters = Filters;
	}

	virtual uLang::VerseAssist::ESearchFilters GetActiveTileMenuFilters() override
	{
		return this->ActiveFilters;
	}
	
	virtual bool ExecuteCommandWithName(const FString& CommandId) override
	{
		const TSharedPtr<const FUICommandInfo> UICommand = this->GetCommandInfoWithName(CommandId);
		if (UICommand == nullptr)
		{
			return false;
		}
		return this->CommandList->TryExecuteAction(UICommand.ToSharedRef());
	}
	
	virtual TSharedPtr<const FUICommandInfo> GetCommandInfoWithName(const FString& CommandId) override
	{
		const SVplHostUICommands& Commands = SVplHostUICommands::Get();
		const TArray<TSharedPtr<FUICommandInfo>>& UICommandInfos = Commands.Commands;
		for (const TSharedPtr<const FUICommandInfo> UICommand : UICommandInfos)
		{
			if (!UICommand.IsValid())
			{
				continue;
			}
				
			if (UICommand->GetCommandName().ToString() == CommandId)
			{
				return UICommand;
			}
		}
		return nullptr;
	}
	
	
	//~ End IVplHost interface

	//~ Begin SWidget interface
	virtual bool HasKeyboardFocus() const override;
	virtual FReply OnFocusReceived(const FGeometry& MyGeometry, const FFocusEvent& InFocusEvent) override;
	virtual bool SupportsKeyboardFocus() const override;
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;
	virtual FNavigationReply OnNavigation(const FGeometry& MyGeometry, const FNavigationEvent& InNavigationEvent) override;
	//~ End SWidget interface

	TSharedPtr<SNewTileMenuEditableTextBox> GetTextBox() { return TextBox; }
	
private:
	void InitializeCommandList();
	TSharedRef<SVplHost> MakeTileMenu(const IVplTileMenuPolicy& InTileMenuPolicy);
	void FocusTileMenu();
	void CloseTileMenu();
	void RequestTileMenuOpen(const TSharedPtr<Verse::FTile>& Context, const bool IsInterlinePicked, const bool IsEditMode);

	FReply OnTileMenuSelection(const TSharedPtr<Verse::FTile>& PickedTile, const bool);
	FReply OnProgramTilePicked(const TSharedPtr<Verse::FTile>& PickedTile, const bool bInterlinePicked);

	void OnTextInputNTM(const FText& Input);
	void OnTextCommitNTM(const FText& Input, ETextCommit::Type CommitInfo);
	void OnTextInputInsert(const FText& Input);
	void OnTextCommitInsert(const FText& Input, ETextCommit::Type CommitInfo);
	void OnTextInputSearch(const FText& Input);
	void OnTextCommitSearch(const FText& Input, ETextCommit::Type CommitInfo);
	void OnTileMenuSearch(const FText& SearchStr);
	
	/// Holds all information about what commands this host has and the key-to-action mappings.
	TSharedPtr<FUICommandList> CommandList;

	// Filter Buttons
	FReply OnFilterSelected(const uLang::VerseAssist::ESearchFilters Filters);
	void OnFilterReleased();
	TSharedRef<ITableRow> OnGenerateTile(TSharedPtr<SFilterData> InItem, const TSharedRef<STableViewBase>& OwnerTable);
	TArray<TSharedPtr<SFilterData>> FilterButtonData;
	TSharedPtr < STileView< TSharedPtr<SFilterData> >> FilterButtons;

	// Views
	TWeakPtr<SVplHost> OuterHost;
	TSharedPtr<SOverlay> InnerOverlay;
	TSharedPtr<IVplWidget> InnerVplWidget;
	TSharedPtr<IVplIde> DevEnvironment;

	// Find in file
	TSharedPtr<SEditableTextBox> SearchBox;
	TArray<FText> Searches;
	int32 SearchIdxFromLast = 0;
	FText LastSearchText;

	// Tile menu
	TSharedPtr<IVplTileMenuPolicy> TileMenuPolicy;
	SOverlay::FOverlaySlot* TileMenuSlot = nullptr;
	TSharedPtr<SVplHost> TileMenu;
	TSharedPtr<FVplTileMenuSource> TileMenuDataSrc;
	TSharedPtr<SNewTileMenuEditableTextBox> TextBox;
	TSharedPtr<SImage> BackgroundVingette;

	FOnTextChanged OnSearchTextChanged;
	int32 NumTextSamplesUsed = 0;
	uLang::VerseAssist::ESearchFilters ActiveFilters = uLang::VerseAssist::ESearchFilters::All;
	bool TileMenuRequested = false;
};

bool SVplHost::RequestNav(Verse::Vst::TNodePtr<Verse::Vst::Node> VstNode)
{
	if (VstNode.IsValid())
	{
		return InnerVplWidget->RequestNav(VstNode);
	}
	else
	{
		return false;
	}
}

bool SVplHost::RequestNav(Verse::Vst::TNodeRef<Verse::Vst::Node> VstNode)
{	
	return InnerVplWidget->RequestNav(VstNode);
}

bool SVplHost::RequestNav(int32 LineNumber)
{
	return InnerVplWidget->RequestNav(LineNumber);
}

TSharedRef<IVplHost> CreateNewVplHost(TSharedRef<Verse::CVplModel> VplModel, const TSharedRef<IVplIde>& DevEnvironment, const FVplHostSchemaConfig& SchemaConfig)
{
	FVplWidgetSchemaConfig DefaultViewConfig;
	return SNew(SVplHost, VplModel, DevEnvironment, DefaultViewConfig).TileMenuPolicy(SchemaConfig.TileMenuPolicy);
}

void SVplHost::OnTextInputInsert(const FText& Input)
{
	FText TrimmedInput = FText::TrimPreceding(Input);
	InnerVplWidget->RequestInsertText(FULangConversionUtils::FStringToULangStr(TrimmedInput.ToString()));

	OnSearchTextChanged.ExecuteIfBound(TrimmedInput);
}

void SVplHost::OnTextCommitInsert(const FText& Input, ETextCommit::Type CommitInfo)
{
	if (CommitInfo == ETextCommit::OnEnter)
	{
		const auto& ULangInputStr = FULangConversionUtils::FStringToULangStr(Input.ToString());
		FSlateApplication::Get().SetKeyboardFocus(InnerVplWidget->AsWidget());
		if (OuterHost.IsValid() && OuterHost.Pin()->TileMenu.IsValid() && OuterHost.Pin()->TileMenu->InnerVplWidget.IsValid())
		{
			TextBox->SetText(FText::FromString(TEXT("")));
			InnerVplWidget->RequestInsertText(uLang::CUTF8String());
		}
	}
}

void SVplHost::OnTextInputNTM(const FText& Input)
{
	// NOTE: (YiLiangSiew) We don't want to do anything if the NTM isn't actually open and requested.
	// This avoids expensive auto-completion being requested should there be no need for it (since losing
	// focus when the NTM is closed also triggers a text commit, thus triggering this function as well.)
	if (!this->GetOuterHost()->IsTileMenuRequested())
	{
		return;
	}
	const FText TrimmedInput = FText::TrimPreceding(Input);
	InnerVplWidget->RequestPreviewText(FULangConversionUtils::FStringToULangStr(TrimmedInput.ToString()));
	OnSearchTextChanged.ExecuteIfBound(TrimmedInput);
}

void SVplHost::OnTextCommitNTM(const FText& Input, ETextCommit::Type CommitInfo)
{
	if (CommitInfo == ETextCommit::OnEnter)
	{
		const auto& ULangInputStr = FULangConversionUtils::FStringToULangStr(Input.ToString());
		if (OuterHost.IsValid() && OuterHost.Pin()->TileMenu && OuterHost.Pin()->TileMenu->InnerVplWidget)
		{
			if (OuterHost.Pin()->TileMenu->InnerVplWidget->PickSelectedTile().IsEventHandled())
			{
				TextBox->SetText(FText::FromString(TEXT("")));
				InnerVplWidget->RequestPreviewText("");
			}
		}
		FSlateApplication::Get().SetKeyboardFocus(InnerVplWidget->AsWidget());
	}
}

void SVplHost::OnTextInputSearch(const FText& Input)
{
	FText TrimmedInput = FText::TrimPreceding(Input);

	InnerVplWidget->RequestSearchText(Input, false);

	OnSearchTextChanged.ExecuteIfBound(TrimmedInput);
}


void SVplHost::OnTextCommitSearch(const FText& Input, ETextCommit::Type CommitInfo)
{
	if (CommitInfo == ETextCommit::OnEnter)
	{
		const auto& ULangInputStr = FULangConversionUtils::FStringToULangStr(Input.ToString());

		if (Searches.Num() == 0 || Searches.Last().CompareTo(Input) != 0)
		{
			Searches.Add(Input);
		}

		SearchIdxFromLast = 0;

		InnerVplWidget->RequestSearchText(Input, true);
	}
}

void SVplHost::OnTileMenuSearch(const FText& SearchStr)
{
	if (TileMenuDataSrc.IsValid())
	{
		TileMenuDataSrc->RefreshUsingCachedContext(FULangConversionUtils::FStringToULangStr(FText::TrimPreceding(SearchStr).ToString()), this->GetActiveTileMenuFilters());
	}
}

// TODO: (YiLiangSiew) Cannot make this take a const reference instead because it doesn't play nice with the `FOnClicked::CreateSP` call.
FReply SVplHost::OnFilterSelected(const uLang::VerseAssist::ESearchFilters Filters)
{
	if (this->GetOuterHost().IsValid()) {
		this->OuterHost.Pin()->SetActiveTileMenuFilters(Filters);
	}
	this->OuterHost.Pin()->OnTileMenuSearch(this->SearchBox->GetSearchText());
	return FReply::Handled();
}

void SVplHost::OnFilterReleased()
{
	this->FocusSearchBox();
	return;
}

TSharedRef<ITableRow> SVplHost::OnGenerateTile(TSharedPtr<SFilterData> InItem, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(STableRow< TSharedPtr<FString> >, OwnerTable)
		.Content()
		[
			SNew(SBox)
			.Padding(2.0f)
			[
				SNew(SButton)
			//.ButtonStyle(&FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("ToolBar.Button"))
			.Text(FText::FromString((*InItem->FilterName)))
				.OnClicked(FOnClicked::CreateSP(this, &SVplHost::OnFilterSelected, InItem->Filters))
				.OnReleased(FSimpleDelegate::CreateSP(this, &SVplHost::OnFilterReleased))
			]
		];
}

void SVplHost::Construct(const FArguments& Args, TSharedRef<Verse::CVplModel> InVplModel, const TSharedRef<IVplIde>& InDevEnvironment, const FVplWidgetSchemaConfig& ViewConfig)
{
	this->InitializeCommandList();
	static const float ScrollBarSpacerSize = 16.0f; // `nicka : probably kill the scrollbars, and replace with minimap. That would clean this up.

	const TSharedRef<SScrollBar> VerticalScrollBar = SNew(SScrollBar)
		.Orientation(EOrientation::Orient_Vertical);
	const TSharedRef<SScrollBar> HorizontalScrollBar = SNew(SScrollBar)
		.Orientation(EOrientation::Orient_Horizontal);

	FVplHostInfo VplHostInfo;
	VplHostInfo.VplHost = SharedThis(this);
	VplHostInfo.HostVerticalScrollBar = VerticalScrollBar;
	VplHostInfo.HostHorizontalScrollBar = HorizontalScrollBar;

	FVplWidgetSchemaConfig InnerViewConfig = ViewConfig;
	if (!ViewConfig.TilePickedHandler.IsBound())
	{
		InnerViewConfig.TilePickedHandler.BindRaw(this, &SVplHost::OnProgramTilePicked);
	}

	TSharedRef<IVplWidget> VplWidget = CreateNewVplWidget(InVplModel, VplHostInfo, InnerViewConfig);
	InnerVplWidget = VplWidget;

	if (Args._TileMenuPolicy.IsSet())
	{
		TileMenuPolicy = Args._TileMenuPolicy.GetValue();
	}
	else // Use default policy
	{
		TileMenuPolicy = MakeShared<FRightAlignedTileMenuPolicy>();
	}

	OnSearchTextChanged = Args._OnSearchTextChanged;
	TileMenuRequested = false;
	DevEnvironment = InDevEnvironment;

	SFilterData FilterNone;
	FilterNone.FilterName = "All";
	FilterNone.Filters = uLang::VerseAssist::ESearchFilters::All;
	FilterButtonData.Add(MakeShared<SFilterData>(FilterNone));

	SFilterData ModulesFilter;
	ModulesFilter.FilterName = "Module";
	ModulesFilter.Filters = uLang::VerseAssist::ESearchFilters::Modules;
	FilterButtonData.Add(MakeShared<SFilterData>(ModulesFilter));

	SFilterData ClassesFilter;
	ClassesFilter.FilterName = "Classes";
	ClassesFilter.Filters = uLang::VerseAssist::ESearchFilters::Classes;
	FilterButtonData.Add(MakeShared<SFilterData>(ClassesFilter));

	SFilterData EnumsFilter;
	EnumsFilter.FilterName = "Enums";
	EnumsFilter.Filters = uLang::VerseAssist::ESearchFilters::Enums;
	FilterButtonData.Add(MakeShared<SFilterData>(EnumsFilter));

	SFilterData ProcsFilter;
	ProcsFilter.FilterName = "Function";
	ProcsFilter.Filters = uLang::VerseAssist::ESearchFilters::Functions;
	FilterButtonData.Add(MakeShared<SFilterData>(ProcsFilter));

	SFilterData VariablesFilter;
	VariablesFilter.FilterName = "Variable";
	VariablesFilter.Filters = uLang::VerseAssist::ESearchFilters::Variables;
	FilterButtonData.Add(MakeShared<SFilterData>(VariablesFilter));

	const float scale = 1.0f;

	ChildSlot
	[SNew(SDPIScaler).DPIScale(Args._TileMenuPolicy.IsSet() ? 1.0f : scale)[
		SNew(SBorder)
			.Padding(0)
			.BorderBackgroundColor(FLinearColor(0.2f, 0.2f, 0.2f, 0.0f))
			[
				SAssignNew(InnerOverlay, SOverlay)
				+ SOverlay::Slot()
				[
					// VPL | Error list
					SNew(SSplitter)
					+ SSplitter::Slot()
					.Value(0.6f)
					[
						// VPL View
						SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight()
						[
							SNew(SBorder)
							[
								SNew(SHorizontalBox)
								.Visibility(!Args._bEnableSearchBar ? EVisibility::Collapsed : EVisibility::SelfHitTestInvisible)
								+ SHorizontalBox::Slot().AutoWidth()
								[
									SAssignNew(FilterButtons, STileView< TSharedPtr<SFilterData> >)
										.ItemWidth(100) // NOTE: (YiLiangSiew) Need to find a better way to set this width heuristically
										.ItemHeight(28)
										.ListItemsSource(&FilterButtonData)
										.Orientation(EOrientation::Orient_Horizontal)
										.OnGenerateTile(this, &SVplHost::OnGenerateTile)
										.ListItemsSource(&FilterButtonData)
										.SelectionMode(ESelectionMode::Multi)
										.IsFocusable(false)
								]
							]
						]
						+ SVerticalBox::Slot()
						.Padding(FMargin(3.f, 4.f, 4.f, 3.f))
						.AutoHeight()
						[
							SAssignNew(TextBox, SNewTileMenuEditableTextBox)
							.Padding(FMargin(5.f, 3.f, 5.f, 3.f))
							.OnTextChanged(this, &SVplHost::OnTextInputNTM )
							.OnTextCommitted(this,  &SVplHost::OnTextCommitNTM )
							.ClearKeyboardFocusOnCommit(false)
							.Visibility(Args._bEnableSearchBar ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed)
							.Font(VplStyle().MonospaceCodeFont)
						]
						+ SVerticalBox::Slot()
						.Padding(FMargin(5.f, 5.f, 5.f, 2.f))
						.AutoHeight()
						[
							SAssignNew(SearchBox, SEditableTextBox)
							.Padding(FMargin(5.f, 3.f, 5.f, 3.f))
							.OnTextChanged(this, &SVplHost::OnTextInputSearch)
							.OnTextCommitted(this, &SVplHost::OnTextCommitSearch)
							//.Nav
							.ClearKeyboardFocusOnCommit(false)
							.Visibility(EVisibility::Collapsed)
						]
						+ SVerticalBox::Slot()
						[
							SNew(SHorizontalBox)
							+ SHorizontalBox::Slot()
							[
								SNew(SBorder)
								.BorderBackgroundColor(FLinearColor(0.2f, 0.2f, 0.2f, 0.0f))
								[
								InnerVplWidget->AsWidget()
								]
							]
							+ SHorizontalBox::Slot()
								.AutoWidth()
							[
								VerticalScrollBar
							]
						]
						+ SVerticalBox::Slot()
							.Padding( 0.0f, 0.0f, ScrollBarSpacerSize, 0.0f )
							.AutoHeight()
						[
							HorizontalScrollBar
						]
					]
				]
			]
		]
	];

	TextBox->InnerVplWidget = InnerVplWidget;
	// TODO: (YiLiangSiew) Set monospace font for NTM as well
	TextBox->SetAutoWrapText(false);
	// NOTE: (YiLiangSiew) We do this because the multi-line edit Slate widget intercepts navigation events first
	// in order to navigate text, and we want to give navigation events instead.
	// We allow for [Ctrl] to be an overriding modifier in all cases (i.e. if [Ctrl] is held it means "navigate the text field,
	// not the NTM")
	TextBox->SetOnKeyDownHandler(FOnKeyDown::CreateLambda(
		[this](const FGeometry& Geometry, const FKeyEvent& InKeyEvent)
		{
			const FKey Key = InKeyEvent.GetKey();
			if (Key == FGenericPlatformInput::GetGamepadAcceptKey() || (Key == EKeys::Enter && !InKeyEvent.IsControlDown() && !InKeyEvent.IsAltDown() && !InKeyEvent.IsShiftDown())) {
				this->OnTextCommitNTM(TextBox->GetText(), ETextCommit::OnEnter);
				return FReply::Handled();
			}
			int32 NavDirection = 0;	   // -1 is up, 1 is down, 0 is no nav
			if (Key == EKeys::Down || Key == EKeys::Gamepad_DPad_Down || Key == EKeys::Gamepad_LeftStick_Down)
			{
				NavDirection = 1;
			}
			else if (Key == EKeys::Up || Key == EKeys::Gamepad_DPad_Up || Key == EKeys::Gamepad_LeftStick_Up)
			{
				NavDirection = -1;
			}
			if (NavDirection != 0)
			{
				bool bNavigateNTM = false;
				const FTextLocation CaretPos = TextBox->GetCursorLocation();
				if (CaretPos.IsValid())
				{
					const int32 CaretLineIndex = CaretPos.GetLineIndex();
					const FString Text = TextBox->GetText().ToString();
					TArray<FString> Lines;
					// TODO: (YiLiangSiew) This is slow for large text blocks...could be a problem in the future.
					const int32 NumLines = Text.ParseIntoArrayLines(Lines, false);
					if (NumLines == 0)
					{
						bNavigateNTM = true;
					}
					else if (CaretLineIndex == 0 && NavDirection == -1)
					{
						bNavigateNTM = true;
					}
					else if (CaretLineIndex == NumLines - 1 && NavDirection == 1)
					{
						bNavigateNTM = true;
					}
					else
					{
						bNavigateNTM = false;
					}
				}
				if (InKeyEvent.IsControlDown())
				{
					bNavigateNTM = true;
				}
				if (bNavigateNTM && this->InnerVplWidget)
				{
					switch (NavDirection)
					{
						case 1:
							// NOTE: (YiLiangSiew) We call `MoveCursor` directly because `RequestNav`
							// passes event handling to the widget, which ignores subsequent events
							// (i.e. holding down the key won't work when we do so)
							this->InnerVplWidget->MoveCursor(ECursorMoveDirection::Down);
							break;
						case -1:
							this->InnerVplWidget->MoveCursor(ECursorMoveDirection::Up);
							break;
						default:
							break;
					}
					return FReply::Handled();
				}
			}
			return FReply::Unhandled();
		}));
}

bool SVplHost::HasKeyboardFocus() const
{
	return SCompoundWidget::HasKeyboardFocus() || (InnerVplWidget && InnerVplWidget->AsWidget()->HasKeyboardFocus());
}

FReply SVplHost::OnFocusReceived(const FGeometry& /*MyGeometry*/, const FFocusEvent& InFocusEvent)
{
	FReply Reply = FReply::Handled();
	if (InnerVplWidget && OuterHost.IsValid())
	{
		Reply.SetUserFocus(TextBox->AsShared(), InFocusEvent.GetCause());
	}
	else if (TileMenu.IsValid())
	{
		Reply.SetUserFocus(TileMenu->GetTextBox()->AsShared(), InFocusEvent.GetCause());
	}
	else if (InnerVplWidget)
	{
		Reply.SetUserFocus(InnerVplWidget->AsWidget(), InFocusEvent.GetCause());
	}

	return Reply;
}

bool SVplHost::SupportsKeyboardFocus() const
{
	return SCompoundWidget::SupportsKeyboardFocus() || (InnerVplWidget && InnerVplWidget->AsWidget()->SupportsKeyboardFocus());
}

FReply SVplHost::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	if (this->CommandList->ProcessCommandBindings(InKeyEvent))
	{
		return FReply::Handled();
	}
	
	const FKey PressedKey = InKeyEvent.GetKey();

	// TODO: (YiLiangSiew) Determine whether this is still required; if not, delete it.
	if (PressedKey == EKeys::CapsLock)
	{
		FSlateApplication::Get().SetKeyboardFocus(TextBox);
		return FReply::Handled();
	}

	if (PressedKey == EKeys::SpaceBar)
	{
		FSlateApplication::Get().SetKeyboardFocus(TextBox);
		return FReply::Handled();
	}
	else if (PressedKey == EKeys::Up)
	{
		FSlateApplication::Get().SetKeyboardFocus(TextBox);
		return FReply::Handled();
	}
	else if (PressedKey == EKeys::Down)
	{
		FSlateApplication::Get().SetKeyboardFocus(TextBox);
		return FReply::Handled();
	}

	return FReply::Unhandled();
}

FNavigationReply SVplHost::OnNavigation(const FGeometry& MyGeometry, const FNavigationEvent& InNavigationEvent)
{
	if (InNavigationEvent.GetNavigationType() == EUINavigation::Up)
	{
		if (SearchIdxFromLast == Searches.Num() - 1)
		{
			return FNavigationReply::Escape();
		}

		FSlateApplication::Get().SetKeyboardFocus(SearchBox);
		if((Searches.Num() - 1) - (SearchIdxFromLast) > 0) SearchIdxFromLast++;
		SearchIdxFromLast = FMath::Min(Searches.Num() - 1, SearchIdxFromLast + 1);
		SearchBox->SetText(Searches[(Searches.Num() - 1) - SearchIdxFromLast]);
		return FNavigationReply::Stop();
	}
	else if (InNavigationEvent.GetNavigationType() == EUINavigation::Down)
	{
		if (SearchIdxFromLast == 0)
		{
			return FNavigationReply::Escape();
		}

		FSlateApplication::Get().SetKeyboardFocus(SearchBox);
		SearchIdxFromLast = FMath::Max(0, SearchIdxFromLast - 1);
		SearchBox->SetText(Searches[(Searches.Num() - 1) - SearchIdxFromLast]);
		return FNavigationReply::Stop();
	}

	return FNavigationReply::Escape();
}

void SVplHost::RequestTileMenuOpen(const TSharedPtr<Verse::FTile>& Context, const bool IsInterlinePicked, const bool IsEditMode)
{
	if (!TileMenuPolicy.IsValid())
	{
		return;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(SVplHost::RequestTileMenuOpen);

	this->TileMenuRequested = true;
	if (!TileMenu.IsValid())
	{
		MakeTileMenu(*TileMenuPolicy);
	}
	verify(Context.IsValid());
	const Verse::Vst::TNodePtr<Verse::Vst::Node> VstContext = Context->GetVstNode();
	uLang::CUTF8String FilterStr = "";
	verify(TileMenu->TextBox.IsValid());
	// NOTE: (YiLiangSiew) If we are editing an existing VST node, use its source to filter by.
	// If not, blank string will start as the filter for the search.
	if (this->InnerVplWidget->IsEditMode())
	{
		const uLang::TSPtr<VplTextBuffer::VplTextBufferDataOpaque> TextBuffer = this->InnerVplWidget->GetModelTextBuffer();
		verify(TextBuffer.IsValid());
		const Verse::SLocus& VstNodeLocus = VstContext->Whence();
		const uLang::CUTF8String CurrentSourceText = GenerateTextBufferFullText(TextBuffer);
		const uLang::CUTF8StringView CurrentVstNodeStringView = TextRangeToStringView(CurrentSourceText, VstNodeLocus);
		const uLang::SIdxRange VstNodeTextRange = CurrentSourceText.ToStringView().SubRange(CurrentVstNodeStringView);
		FilterStr = CurrentVstNodeStringView;
	}
	// NOTE: (YiLiangSiew) We refresh the tile menu's data source first with all the completion candidates as source code.
	// _Then_ we update the search box's filter text if necessary.
	// TODO: (YiLiangSiew) This is kind of silly, because `SetText` is bound to a callback that again regenerates the source text
	// again. Need to get rid of this double-refresh.
	this->TileMenuDataSrc->Refresh(VstContext, FilterStr, this->GetActiveTileMenuFilters(), IsInterlinePicked, IsEditMode,
		DevEnvironment->GetBuildManagerRef());
	if (FilterStr.IsEmpty())
	{
		this->TileMenu->TextBox->SetText(FText());
	}
	else
	{
		this->TileMenu->TextBox->SetText(FText::FromString(FULangConversionUtils::ULangStrToFString(FilterStr)));
	}
	this->FocusTileMenu();
}

void SVplHost::InitializeCommandList()
{
	SVplHostUICommands::Register();
	this->CommandList = MakeShared<FUICommandList>();
	this->CommandList->MapAction(SVplHostUICommands::Get().Command_CloseTileMenu, FExecuteAction::CreateSP(this, &SVplHost::CloseTileMenu));
}

TSharedRef<SVplHost> SVplHost::MakeTileMenu(const IVplTileMenuPolicy& InTileMenuPolicy)
{
	FVplTileMenuLayout TileMenuLayout;
	// The tile menu should not have a tile menu of its own
	TileMenuLayout = InTileMenuPolicy.GetTileMenuLayout(SharedThis(this));
	if (!TileMenu.IsValid() && DevEnvironment.IsValid())
	{
		FVplHostSchemaConfig TileMenuConfig;
		TileMenuConfig.TileMenuPolicy.Emplace(nullptr);

		// Config for new tile menu
		FVplWidgetSchemaConfig VplWidgetConfig;
		VplWidgetConfig.bEnableMutations = false;
		VplWidgetConfig.CursorControlPolicy.Emplace(MakeShared<IRootTileOnlyNavPolicy>());
		VplWidgetConfig.TilePickedHandler.BindRaw(this, &SVplHost::OnTileMenuSelection);
		VplWidgetConfig.bIsTileMenu = true;
		
		TileMenuDataSrc = MakeShared<FVplTileMenuSource>(DevEnvironment.ToSharedRef());
		TSharedRef<Verse::CVplModel> TileMenuModel = MakeShared<Verse::CVplModel>(TileMenuDataSrc.ToSharedRef());
		// TODO: (YiLiangSiew) Should consolidate `CreateNewVplHost` with this.
		TileMenu = SNew(SVplHost, TileMenuModel, DevEnvironment.ToSharedRef(), VplWidgetConfig)
			.TileMenuPolicy(TSharedPtr<IVplTileMenuPolicy>(nullptr))
			.bEnableSearchBar(true)
			.OnSearchTextChanged(this, &SVplHost::OnTileMenuSearch);
		TileMenu->OuterHost = SharedThis(this);
	}
	TSharedRef<SBorder> TileMenuWrapper = SNew(SBorder)
		.BorderImage(FCoreStyle::Get().GetBrush("ToolPanel.GroupBorder"))
		.BorderBackgroundColor(FLinearColor(0.1f, 0.1f, 0.2f, 0.9f))
		.Padding(0)
		[
			TileMenu.ToSharedRef()
		];

	TSharedPtr<SBoxPanel> TileMenuContainer;
	if (TileMenuLayout.Alignment == FVplTileMenuLayout::Top)
	{
		SAssignNew(TileMenuContainer, SVerticalBox)
			+ SVerticalBox::Slot()
				.FillHeight(TileMenuLayout.CoveragePercent)
			[
				TileMenuWrapper
			]
			+ SVerticalBox::Slot()
				.FillHeight(1.f - TileMenuLayout.CoveragePercent);
	}
	else if (TileMenuLayout.Alignment == FVplTileMenuLayout::Bottom)
	{
		SAssignNew(TileMenuContainer, SVerticalBox)
			+ SVerticalBox::Slot()
				.FillHeight(1.f - TileMenuLayout.CoveragePercent)
			+ SVerticalBox::Slot()
				.FillHeight(TileMenuLayout.CoveragePercent)
			[
				TileMenuWrapper
			];
	}
	else if (TileMenuLayout.Alignment == FVplTileMenuLayout::Left)
	{
		SAssignNew(TileMenuContainer, SHorizontalBox)
			+ SHorizontalBox::Slot()
				.FillWidth(TileMenuLayout.CoveragePercent)
			[
				TileMenuWrapper
			]
			+ SHorizontalBox::Slot()
				.FillWidth(1.f - TileMenuLayout.CoveragePercent);
	}
	else if (TileMenuLayout.Alignment == FVplTileMenuLayout::Right)
	{
		SAssignNew(TileMenuContainer, SHorizontalBox)
			+ SHorizontalBox::Slot()
				.FillWidth(1.f - TileMenuLayout.CoveragePercent)
			+ SHorizontalBox::Slot()
				.FillWidth(TileMenuLayout.CoveragePercent)
			[
				TileMenuWrapper
			];
	}
	else if (TileMenuLayout.Alignment == FVplTileMenuLayout::Scaled)
	{
		TSharedPtr<SBoxPanel> TileMenuContainer2;
		SAssignNew(TileMenuContainer2, SVerticalBox)
			+ SVerticalBox::Slot()
				.FillHeight(TileMenuLayout.CoveragePercent * .3f)
			+ SVerticalBox::Slot()
				.FillHeight(TileMenuLayout.CoveragePercent)
			[
				TileMenuWrapper
			]
			+ SVerticalBox::Slot()
				.FillHeight(TileMenuLayout.CoveragePercent * .2f);

		SAssignNew(TileMenuContainer, SHorizontalBox)
			+ SHorizontalBox::Slot()
				.FillWidth(TileMenuLayout.CoveragePercent * .8f)
			+ SHorizontalBox::Slot()
				.FillWidth(TileMenuLayout.CoveragePercent)
			[
				TileMenuContainer2.ToSharedRef()
			]
			+ SHorizontalBox::Slot()
				.FillWidth(TileMenuLayout.CoveragePercent* 0.15f);
	}

	if (!BackgroundVingette)
	{
		InnerOverlay->AddSlot()
		[
			SAssignNew(BackgroundVingette, SImage)
				.ColorAndOpacity(FSlateColor(FLinearColor(0.0f, 0.0f, 0.0f, 0.26f)))
				.Image(VplStyle().SolidWhite)
		];
	}

	if (TileMenuSlot == nullptr)
	{
		InnerOverlay->AddSlot().Expose(TileMenuSlot);
	}

	TileMenuSlot->SetPadding(TileMenuLayout.Padding);
	TileMenuSlot->AttachWidget(TileMenuContainer.ToSharedRef());

	return TileMenu.ToSharedRef();
}

void SVplHost::FocusTileMenu()
{
	if (TileMenu.IsValid())
	{
		if (ensure(TileMenuSlot))
		{
			TileMenuSlot->GetWidget()->SetVisibility(EVisibility::Visible);
			float ErrorHeat = 10.0f;
			TWeakPtr<FActiveTimerHandle> CursorErrorHeatCooldown;
			CursorErrorHeatCooldown = RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateLambda([&](double InCurrentTime, float InDeltaTime)
				{
					if(!TileMenuSlot->GetWidget()->GetRenderTransform().IsSet())
						return EActiveTimerReturnType::Stop;

					Invalidate(EInvalidateWidgetReason::Paint);
					auto f = FSlateRenderTransform(2.0f, TileMenuSlot->GetWidget()->GetRenderTransform()->GetTranslation()+ FVector2D(ErrorHeat *100.0f));
					TileMenuSlot->GetWidget()->SetRenderTransform(f);
					ErrorHeat = FMath::Lerp(ErrorHeat, 0.0f, FMath::Clamp(InDeltaTime, 0.0f, 1.0f));

					if (const bool CooledOff = FMath::IsNearlyZero(ErrorHeat, 0.01f))
					{
						ErrorHeat = 0.0f;
						return EActiveTimerReturnType::Stop;
					}
					else
					{
						return EActiveTimerReturnType::Continue;
					}
				}));
		}

		TSharedPtr<IVplWidget> VplWidget = TileMenu->GetVplWidget();
		FSlateApplication::Get().SetKeyboardFocus(TileMenu->TextBox);

		if (BackgroundVingette.IsValid())
		{
			BackgroundVingette->SetVisibility(EVisibility::Visible);
		}
	}
}

void SVplHost::CloseTileMenu()
{
	// NOTE: (YiLiangSiew) When called, this host should be the _actual_ NTM's host. (i.e. the `SWidget` of this host _is_ the NTM.)
	// TODO: (YiLiangSiew) This logic needs to be cleaned up so that this branch is not needed.
	if (!this->OuterHost.IsValid() || !this->OuterHost.Pin()->IsTileMenuRequested())
	{
		return;
	}
	TSharedPtr<SVplHost> NTMVplHost = this->OuterHost.Pin();
	NTMVplHost->TileMenuRequested = false;
	TSharedPtr<SVplHost> CurTileMenu = NTMVplHost->TileMenu;
	if (CurTileMenu.IsValid())
	{
		if ((CurTileMenu->HasKeyboardFocus() || CurTileMenu->TextBox->HasKeyboardFocus()) && InnerVplWidget.IsValid())
		{
			FSlateApplication::Get().SetKeyboardFocus(NTMVplHost->InnerVplWidget->AsWidget());
		}

		//
		// @TODO: Animate this
		if (ensure(NTMVplHost->TileMenuSlot))
		{
			// Resetting the NTM
			// TileMenu->InnerVplWidget->RequestPreviewText(uLang::CUTF8String());
			// TileMenu->TextBox->SetText(FText::FromString(TEXT("")));

			//RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateRaw(this, &SVplHost::AnimateOut, FSlateApplication::Get().GetCurrentTime(), .25f));
			NTMVplHost->TileMenuSlot->GetWidget()->SetVisibility(EVisibility::Collapsed);
		}

		if (NTMVplHost->BackgroundVingette.IsValid())
		{
			NTMVplHost->BackgroundVingette->SetVisibility(EVisibility::Collapsed);
		}
	}
}

// TODO: (YiLiangSiew) This takes an unnamed `bool` argument due to this and OnProgramTileSelection sharing the
// callback signature for the UE event. They really should be split out.
FReply SVplHost::OnTileMenuSelection(const TSharedPtr<Verse::FTile>& PickedTile, const bool)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SVplHost::OnTileMenuSelection);

	if (PickedTile.IsValid() && InnerVplWidget.IsValid())
	{
		Verse::Vst::TNodeRef<Verse::Vst::Node> VstNode = PickedTile->GetVstNode();
		
		// TODO: (YiLiangSiew) This is all rather inefficient. Better yet is to just re-work the entire procedure of how the NTM
		// selects a tile; it should be the same as indexing into the array of `SCompletionItem`s with their original source text
		// directly.
		const TSharedPtr<IVplWidget> EditorWidget = this->InnerVplWidget;
		verify(EditorWidget.IsValid());
		const FVplCursorLocation* CursorLocationInEditor = EditorWidget->GetCursorLoc();
		verify(CursorLocationInEditor != nullptr);
		const TSharedPtr<Verse::FTile> CurrentTileSelectedInEditor = CursorLocationInEditor->Tile;
		verify(CurrentTileSelectedInEditor.IsValid());
		const Verse::Vst::TNodeRef<Verse::Vst::Node>& CurrentVstNodeSelectedInEditor = CurrentTileSelectedInEditor->GetVstNode();
		verify(CurrentVstNodeSelectedInEditor.IsValid());
		const Verse::SLocus& LocusOfCurrentVstNodeSelectedInEditor = CurrentVstNodeSelectedInEditor->Whence();
		const uLang::TSPtr<VplTextBuffer::VplTextBufferDataOpaque> EditorTextBuffer = EditorWidget->GetModelTextBuffer();
		verify(EditorTextBuffer.IsValid());
		const uLang::CUTF8String CurrentEditorSourceText = GenerateTextBufferFullText(EditorTextBuffer);
		const uLang::CUTF8StringView CurrentVstNodeSelectedInEditorStringView = TextRangeToStringView(CurrentEditorSourceText, LocusOfCurrentVstNodeSelectedInEditor);
		// TODO: (YiLiangSiew) Need to write functions to also replace indentation/curly braces VS newlines as needed.
		// TODO: (YiLiangSiew) Expose this option in the NTM through UX.
		const VPLUtils::ELineEndings FinalTextToReplaceLineEndings = VPLUtils::DetermineLineEndingsFromText(CurrentVstNodeSelectedInEditorStringView);

		// NOTE: (YiLiangSiew) Now that we've determined the line endings to use from the original source text,
		// we can go ahead and get the _actual_ text that was typed and then parsed to tiles in the NTM.
		const TSharedPtr<SVplHost> NTMVplHost = this->TileMenu;
		verify(NTMVplHost.IsValid());
		const TSharedPtr<IVplWidget> NTMWidget = NTMVplHost->InnerVplWidget;
		verify(NTMWidget.IsValid());
		const uLang::TSPtr<VplTextBuffer::VplTextBufferDataOpaque> NTMTextBuffer = NTMWidget->GetModelTextBuffer();
		verify(NTMTextBuffer.IsValid());
		const uLang::CUTF8String CurrentNTMSourceText = GenerateTextBufferFullText(NTMTextBuffer);
		const uLang::CUTF8StringView CurrentVstNodeSelectedInNTMStringView = TextRangeToStringView(CurrentNTMSourceText, VstNode->Whence());
		uLang::CUTF8String FinalTextToReplace = CurrentVstNodeSelectedInNTMStringView;
		if (FinalTextToReplaceLineEndings == VPLUtils::ELineEndings::ELineEndings_CRLF)
		{
			VPLUtils::ReplaceWithCRLFLineEndingsForText(FinalTextToReplace);
		}
		else
		{
			VPLUtils::ReplaceWithLFLineEndingsForText(FinalTextToReplace);
		}
		bool bStat = false;
		if (InnerVplWidget->IsEditMode())
		{
			bStat = InnerVplWidget->RequestReplaceText(FinalTextToReplace);
		}
		else
		{
			bStat = InnerVplWidget->RequestInsertText(FinalTextToReplace);
		}
		if (bStat && this->TileMenu != nullptr)
		{
			NTMVplHost->CloseTileMenu();
			return FReply::Handled();
		}
	}
	// NOTE: (YiLiangSiew) If we haven't yet selected a tile, we try to insert the first tile in the list, if any exists.
	else
	{
		// TODO: (YiLiangSiew) This is a workaround; if we don't do this, if there are 2 entries available, the second
		// one will be selected instead of the first. Ideally there should be a specialized version of `MoveCursor`
		// that doesn't play animations, doesn't do extra logic to skip lines etc. so that this won't be necessary.
		TileMenu->InnerVplWidget->MoveCursor(ECursorMoveDirection::Down);
		TileMenu->InnerVplWidget->MoveCursor(ECursorMoveDirection::Up);
		if (!PickedTile.IsValid() || !InnerVplWidget.IsValid())
		{
			return FReply::Unhandled();
		}
		OnTileMenuSelection(PickedTile, false);
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

// TODO: (YiLiangSiew) We are going to pass a lot of stuff, maybe combine interline and edit mode into a struct
// and pass that around. Need to change the delegate signature and a bunch of other callsites but it could be worth the effort.
FReply SVplHost::OnProgramTilePicked(const TSharedPtr<Verse::FTile>& PickedTile, const bool bInterlinePicked)
{
	if (InnerVplWidget.IsValid() && (InnerVplWidget->CanInsertText() || InnerVplWidget->IsEditMode()))
	{
		RequestTileMenuOpen(PickedTile, bInterlinePicked, InnerVplWidget->IsEditMode());
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

TSharedPtr<IVplHost> SVplHost::GetOuterHost()
{
	return OuterHost.Pin();
}

TSharedPtr<IVplHost> SVplHost::GetNTM()
{
	return TileMenu;
}

#undef LOCTEXT_NAMESPACE
