// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ValidatorsWidget.h"

#include "Logic/Services/Interfaces/IDialogService.h"
#include "Algo/Sort.h"
#include "Algo/StableSort.h"
#include "HAL/FileManager.h"
#include "Templates/Greater.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"

#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Text/STextBlock.h"

#include "Models/SubmitToolUserPrefs.h"
#include "Models/JiraIssue.h"
#include "Styling/StyleColors.h"

#define LOCTEXT_NAMESPACE "ValidatorStatesWidget"

namespace ValidatorsColumns
{
	static const FName Type("Type");
	static const FName Name("Name");
	static const FName Required("Required");
	static const FName Status("Status");
	static const FName Actions("Actions");
};

namespace ValidatorSorting
{
	// Sort failures at the top, then in-flight, and passed at the bottom.
	static int32 GetStateRank(EValidationStates InState)
	{
		switch (InState)
		{
		case EValidationStates::Failed:
		case EValidationStates::Timeout:        return 0;
		case EValidationStates::Running:        return 1;
		case EValidationStates::Queued:         return 2;
		case EValidationStates::Not_Run:        return 3;
		case EValidationStates::Valid:          return 4;
		case EValidationStates::Skipped:        return 5;
		case EValidationStates::Not_Applicable: return 6;
		case EValidationStates::Disabled:       return 7;
		default:								return 8;
		}
	}
	
	static int32 GetValidatorRank(const TWeakPtr<const FValidatorBase>& InValidator)
	{
		const TSharedPtr<const FValidatorBase> Pinned = InValidator.Pin();
		return Pinned.IsValid() ? GetStateRank(Pinned->GetValidatorState()) : MAX_int32;
	}

	// Secondary sort key, so validators sharing a rank order deterministically rather than arbitrarily.
	static FString GetSortName(const TWeakPtr<const FValidatorBase>& InValidator)
	{
		const TSharedPtr<const FValidatorBase> Pinned = InValidator.Pin();
		return Pinned.IsValid() ? Pinned->GetValidatorName() : FString();
	}

	// Matches the three values the Required column displays: Success, Complete, Optional.
	static int32 GetRequiredRank(const TWeakPtr<const FValidatorBase>& InValidator)
	{
		const TSharedPtr<const FValidatorBase> Pinned = InValidator.Pin();
		if (!Pinned.IsValid())
		{
			return MAX_int32;
		}

		if (Pinned->Definition->IsRequired)
		{
			return 0;
		}

		return Pinned->Definition->bRequireCompleteWhenOptional ? 1 : 2;
	}
};

namespace ValidatorStatusDisplay
{
	// Shared by the Status text, the row's status stripe and its icon so the three always agree.
	static FLinearColor GetStateColor(const FValidatorBase& InValidator)
	{
		switch (InValidator.GetValidatorState())
		{
		case EValidationStates::Failed:
		case EValidationStates::Timeout:
			return InValidator.Definition->IsRequired ? FAppStyle::GetColor("ValidatorStateFail") : FAppStyle::GetColor("ValidatorStateWarning");
		case EValidationStates::Valid:
		case EValidationStates::Skipped:
		case EValidationStates::Not_Applicable:
			return FAppStyle::GetColor("ValidatorStateSuccess");
		case EValidationStates::Running:
			return FAppStyle::GetColor("ValidatorStateWarning");
		case EValidationStates::Disabled:
			return FAppStyle::GetColor("ValidatorStateDisabled");
		case EValidationStates::Not_Run:
		default:
			return FAppStyle::GetColor("ValidatorStateNormal");
		}
	}

	// A shape per state, so the status reads without relying on red vs green alone.
	static const FSlateBrush* GetStateIcon(EValidationStates InState)
	{
		switch (InState)
		{
		case EValidationStates::Failed:
		case EValidationStates::Timeout:        return FAppStyle::Get().GetBrush("Icons.X");
		case EValidationStates::Valid:          return FAppStyle::Get().GetBrush("Icons.Check");
		case EValidationStates::Running:        return FAppStyle::Get().GetBrush("Icons.Refresh");
		case EValidationStates::Skipped:
		case EValidationStates::Not_Applicable:
		case EValidationStates::Disabled:       return FAppStyle::Get().GetBrush("Icons.Minus");
		case EValidationStates::Queued:
		case EValidationStates::Not_Run:
		default:                                return FAppStyle::Get().GetBrush("Icons.FilledCircle");
		}
	}

	// e.g. "1 failed, 2 running, 7 valid". Buckets follow the auto-sort order and empty ones are left out.
	static FString BuildSectionSummary(const TArray<TWeakPtr<const FValidatorBase>>& InValidators)
	{
		int32 Failed = 0, Running = 0, Queued = 0, NotRun = 0, Valid = 0, Skipped = 0, NotApplicable = 0, Disabled = 0;

		for (const TWeakPtr<const FValidatorBase>& Validator : InValidators)
		{
			const TSharedPtr<const FValidatorBase> Pinned = Validator.Pin();
			if (!Pinned.IsValid())
			{
				continue;
			}

			switch (Pinned->GetValidatorState())
			{
			case EValidationStates::Failed:
			case EValidationStates::Timeout:        ++Failed; break;
			case EValidationStates::Running:        ++Running; break;
			case EValidationStates::Queued:         ++Queued; break;
			case EValidationStates::Valid:          ++Valid; break;
			case EValidationStates::Skipped:        ++Skipped; break;
			case EValidationStates::Not_Applicable: ++NotApplicable; break;
			case EValidationStates::Disabled:       ++Disabled; break;
			case EValidationStates::Not_Run:
			default:                                ++NotRun; break;
			}
		}

		TArray<FString> Parts;
		auto AddPart = [&Parts](int32 InCount, const TCHAR* InLabel)
		{
			if (InCount > 0)
			{
				Parts.Add(FString::Printf(TEXT("%d %s"), InCount, InLabel));
			}
		};

		AddPart(Failed, TEXT("failed"));
		AddPart(Running, TEXT("running"));
		AddPart(Queued, TEXT("queued"));
		AddPart(NotRun, TEXT("not run"));
		AddPart(Valid, TEXT("valid"));
		AddPart(Skipped, TEXT("skipped"));
		AddPart(NotApplicable, TEXT("not applicable"));
		AddPart(Disabled, TEXT("disabled"));

		return FString::Join(Parts, TEXT(", "));
	}
};

void SValidatorsWidget::Construct(const FArguments& InArgs)
{
	Columns = {
		FValidatorColumn(ValidatorsColumns::Name, 1, true, [](TWeakPtr<const FValidatorBase> In) { return MakeTuple(0, ValidatorSorting::GetSortName(In)); }),
		FValidatorColumn(ValidatorsColumns::Required, 100, false, [](TWeakPtr<const FValidatorBase> In) { return MakeTuple(ValidatorSorting::GetRequiredRank(In), ValidatorSorting::GetSortName(In)); }),
		// Ranked rather than sorted on GetStatusText, which embeds a run time that changes while the validator runs.
		FValidatorColumn(ValidatorsColumns::Status, 200, false, [](TWeakPtr<const FValidatorBase> In) { return MakeTuple(ValidatorSorting::GetValidatorRank(In), ValidatorSorting::GetSortName(In)); }),
		FValidatorColumn(ValidatorsColumns::Actions, 200, false, nullptr),
	};

	ModelInterface = InArgs._ModelInterface;
	OnViewLog = InArgs._OnViewLog;

	ChildSlot
	[
		BuildValidatorsView()
	];

	OnFilesRefreshed = ModelInterface->FileRefreshedCallback.AddLambda([this] { ReevaluateValidatorSection(); });
	OnPrepareSubmit = FModelInterface::OnStateChanged.AddLambda([this] (const ESubmitToolAppState InFrom, const ESubmitToolAppState InTo)
		{
			if (InTo == ESubmitToolAppState::Submitting || InFrom == ESubmitToolAppState::Submitting)
			{
				RefreshValidatorView(InTo == ESubmitToolAppState::Submitting);
			}
		});

	LastStateSignature = ComputeStateSignature();
}

SValidatorsWidget::~SValidatorsWidget()
{
	ModelInterface->FileRefreshedCallback.Remove(OnFilesRefreshed);
	FModelInterface::OnStateChanged.Remove(OnPrepareSubmit);
}

void SValidatorsWidget::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	// FTasksService broadcasts when a task finishes, but has no event for a task starting, and
	// OnTasksRunResultUpdated doesn't fire at the start of a run. Polling to catch every transition but only act when the signature changes
	// Rows don't move under the cursor; LastStateSignature stays stale so the re-sort runs once the mouse leaves
	if (!IsHovered() && ComputeStateSignature() != LastStateSignature)
	{
		RefreshSortedSections();
	}
}

uint32 SValidatorsWidget::ComputeStateSignature() const
{
	uint32 Signature = 0;

	for (const TPair<FName, TArray<TWeakPtr<const FValidatorBase>>>& Section : Validators)
	{
		for (const TWeakPtr<const FValidatorBase>& Validator : Section.Value)
		{
			Signature = HashCombineFast(Signature, static_cast<uint32>(ValidatorSorting::GetValidatorRank(Validator)));
		}
	}

	return Signature;
}

void SValidatorsWidget::ReevaluateValidatorSection()
{
	for (const TPair<FName, TArray<TWeakPtr<const FValidatorBase>>>& Pair : Validators)
	{
		for (size_t i = 0;i < Pair.Value.Num();++i)
		{
			FName Section;
			
			if (Pair.Value[i].Pin()->IsEnabled() && Pair.Value[i].Pin()->GetState() == EValidationStates::Not_Applicable)
			{
				Section = InactiveSection;
			}
			else
			{
				Section = ActiveSection;
			}

			if (Section != Pair.Key)
			{
				Validators.FindOrAdd(Section).Add(Pair.Value[i]);
				Validators[Pair.Key].RemoveAt(i);
				--i;
			}
		}
	}
	
	RefreshSortedSections();
}

TSharedRef<SWidget> SValidatorsWidget::BuildValidatorsView(bool bListPreSubmitOperations)
{
	SectionListViews.Reset();
	Validators.Reset();
	
	SortByColumn = NAME_None;
	SortBySection = NAME_None;
	SortMode = EColumnSortMode::None;

	TWeakPtr<FTasksService> ValidatorService = bListPreSubmitOperations ? ModelInterface->GetPreSubmitOperationsService() : ModelInterface->GetValidationService();
	if (const TSharedPtr<FTasksService> PinnedService = ValidatorService.Pin())
	{
		PinnedService->RefreshTasksApplicability();
	}
	
	TArray<TWeakPtr<const FValidatorBase>> ValidatorsArray = bListPreSubmitOperations ? ModelInterface->GetPreSubmitOperations() : ModelInterface->GetValidators();
	ActiveSection = bListPreSubmitOperations ? FName(TEXT("Pre-Submit Operations")) : FName(TEXT("Active Validations"));
	const TCHAR* InactiveScope = ModelInterface->IsLoreMode() ? TEXT("your pending changes") : TEXT("your CL");
	InactiveSection = FName(*FString::Printf(TEXT("Inactive %s (Not Applicable to %s)"), bListPreSubmitOperations ? TEXT("Pre-Submit Operations") : TEXT("Validators"), InactiveScope));

	TSharedRef<SVerticalBox> VBox = SNew(SVerticalBox);
	
	Validators.FindOrAdd(ActiveSection);
	Validators.FindOrAdd(InactiveSection);

	for(const TWeakPtr<const FValidatorBase>& Validator : ValidatorsArray)
	{
		FName DisplayName;

		if (Validator.Pin()->IsEnabled() && Validator.Pin()->GetState() == EValidationStates::Not_Applicable)
		{
			DisplayName = InactiveSection;
		}
		else
		{
			DisplayName = ActiveSection;
		}

		Validators.FindOrAdd(DisplayName).Add(Validator);
	}
	
	if (FSubmitToolUserPrefs::Get()->bAutoSortValidatorsByStatus)
	{
		SortSectionByState(ActiveSection);
		SortSectionByState(InactiveSection);
	}

	AddValidatorSectionToWidget(VBox, ActiveSection, bListPreSubmitOperations);
	AddValidatorSectionToWidget(VBox, InactiveSection, bListPreSubmitOperations);

	return VBox;
}

void SValidatorsWidget::AddValidatorSectionToWidget(TSharedRef<SVerticalBox> InVBox, const FName& InDisplayName, bool InbListPreSubmitOperations)
{
	bool bInitiallyCollapsed = false;
	if (!(InbListPreSubmitOperations && InDisplayName.IsEqual(ActiveSection)))
	{
		bInitiallyCollapsed = !FSubmitToolUserPrefs::Get()->UISectionExpandState.FindOrAdd(InDisplayName, false);
	}

	const TSharedRef<SListView<TWeakPtr<const FValidatorBase>>> SectionListView =
		SNew(SListView<TWeakPtr<const FValidatorBase>>)
		.SelectionMode(ESelectionMode::None)
		.ListItemsSource(&Validators.FindOrAdd(InDisplayName))
		.HeaderRow(ConstructHeadersRow(InDisplayName))
		.OnGenerateRow(this, &SValidatorsWidget::GenerateRow)
		.IsFocusable(false);

	SectionListViews.Add(InDisplayName, SectionListView);

	InVBox->AddSlot()
	.Padding(FMargin(0.f, 2.f))
	.AutoHeight()
	.AttachWidget
	(
		SNew(SExpandableArea)
		.InitiallyCollapsed(bInitiallyCollapsed)
		.BorderImage(FAppStyle::Get().GetBrush("Brushes.Header"))
		.BodyBorderImage(FAppStyle::Get().GetBrush("Brushes.Recessed"))
		.OnAreaExpansionChanged_Lambda([DisplayName = InDisplayName](bool bExpanded) { FSubmitToolUserPrefs::Get()->UISectionExpandState.FindOrAdd(DisplayName, false) = bExpanded; })
		.BorderBackgroundColor_Lambda([DisplayName = InDisplayName, this]
			{
				if (DisplayName.IsEqual(InactiveSection))
				{
					return FAppStyle::GetColor("ValidatorStateSuccess");
				}

				bool bRunning = false;
				bool bValid = true;
				for (const TWeakPtr<const FValidatorBase>& Validator : Validators.FindOrAdd(DisplayName))
				{
					bRunning |= Validator.Pin()->GetIsRunning();
					bValid = bValid && Validator.Pin()->GetHasPassed();

					if (Validator.Pin()->GetValidatorState() == EValidationStates::Failed ||
						Validator.Pin()->GetValidatorState() == EValidationStates::Timeout)
					{
						return FAppStyle::GetColor("ValidatorStateFail");
					}
				}

				if (bValid)
				{
					return FAppStyle::GetColor("ValidatorStateSuccess");
				}

				if (bRunning)
				{
					return FAppStyle::GetColor("ValidatorStateWarning");
				}

				return FAppStyle::GetColor("ValidatorStateNormal"); })
		.HeaderPadding(FMargin(4.0f, 2.0f))
		.Padding(1.0f)
		.AllowAnimatedTransition(true)
		.HeaderContent()
		[
			SNew(SHorizontalBox)
			+SHorizontalBox::Slot()
			.VAlign(VAlign_Center)
			.AutoWidth()			
			[
				SNew(STextBlock)
					.Text_Lambda([DisplayName = InDisplayName] {return FText::FromName(DisplayName); })
			]
			+SHorizontalBox::Slot()
			.VAlign(VAlign_Center)
			.AutoWidth()
			.Padding(8.f, 0.f, 0.f, 0.f)
			[
				// Every inactive validator is Not Applicable, so a breakdown there adds nothing.
				SNew(STextBlock)
					.Visibility_Lambda([this, InDisplayName] { return InDisplayName.IsEqual(ActiveSection) ? EVisibility::Visible : EVisibility::Collapsed; })
					.Text_Lambda([this, DisplayName = InDisplayName]
						{
							const FString Summary = ValidatorStatusDisplay::BuildSectionSummary(Validators.FindOrAdd(DisplayName));
							return Summary.IsEmpty() ? FText::GetEmpty() : FText::FromString(FString::Printf(TEXT("(%s)"), *Summary));
						})
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			[
				SNew(SSpacer)
			]
			+SHorizontalBox::Slot()
			.AutoWidth()
			.HAlign(HAlign_Right)
			.VAlign(VAlign_Center)
			.MaxWidth(700)
			.Padding(0, 1)
			.AutoWidth()
			[
				SNew(SHorizontalBox)
				.Visibility_Lambda([this, InDisplayName] { return InDisplayName.IsEqual(ActiveSection) ? EVisibility::All : EVisibility::Collapsed; })
				+SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SCheckBox)
					.IsChecked_Lambda([this]() { return FSubmitToolUserPrefs::Get()->bAutoSortValidatorsByStatus ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
					.OnCheckStateChanged_Lambda([this](ECheckBoxState InNewState) { FSubmitToolUserPrefs::Get()->bAutoSortValidatorsByStatus = !FSubmitToolUserPrefs::Get()->bAutoSortValidatorsByStatus; SortByColumn = FName();  RefreshSortedSections(); })
					.IsFocusable(false)
				]
				+SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), "InvisibleButton")
					.IsFocusable(false)	
					.OnClicked_Lambda([this]() { FSubmitToolUserPrefs::Get()->bAutoSortValidatorsByStatus = !FSubmitToolUserPrefs::Get()->bAutoSortValidatorsByStatus; SortByColumn = FName(); RefreshSortedSections(); return FReply::Handled(); })
					[
						SNew(STextBlock)
						.Justification(ETextJustify::Left)
						.Font(FAppStyle::Get().GetFontStyle("SmallFont"))
						.MinDesiredWidth(60)
						.Text(FText::FromString(TEXT("Auto-Sort")))
					]
				]
			]
		]
		.BodyContent()
		[
			SNew(SBox)
				.Padding(2.5)
				[
					SectionListView
				]
		]
	);
}

void SValidatorsWidget::RefreshValidatorView(bool bListPreSubmitOperations)
{
	ChildSlot.DetachWidget();
	ChildSlot.AttachWidget(BuildValidatorsView(bListPreSubmitOperations));
}

void SValidatorsWidget::SortSectionByState(const FName& InSection)
{
	if (TArray<TWeakPtr<const FValidatorBase>>* SectionValidators = Validators.Find(InSection))
	{
		Algo::StableSortBy(*SectionValidators, &ValidatorSorting::GetValidatorRank);
	}
}

void SValidatorsWidget::RefreshSortedSections()
{
	// An explicit column sort is the user's choice, so only the ordering is skipped here.
	const bool bSortByState = FSubmitToolUserPrefs::Get()->bAutoSortValidatorsByStatus && SortByColumn.IsNone();

	for (TPair<FName, TArray<TWeakPtr<const FValidatorBase>>>& Section : Validators)
	{
		if (bSortByState)
		{
			Algo::StableSortBy(Section.Value, &ValidatorSorting::GetValidatorRank);
		}

		if (const TSharedPtr<SListView<TWeakPtr<const FValidatorBase>>>* SectionListView = SectionListViews.Find(Section.Key))
		{
			if (SectionListView->IsValid())
			{
				(*SectionListView)->RequestListRefresh();
			}
		}
	}

	LastStateSignature = ComputeStateSignature();
}

TSharedRef<SHeaderRow> SValidatorsWidget::ConstructHeadersRow(const FName& GroupName)
{
	TSharedRef<SHeaderRow> HeaderRow = SNew(SHeaderRow);

	for (size_t i = 0;i<Columns.Num();++i)
	{
		SHeaderRow::FColumn::FArguments args = SHeaderRow::Column(Columns[i].Name);
		args.DefaultLabel(FText::FromName(Columns[i].Name));

		if(Columns[i].SortingFunc != nullptr)
		{
			args.SortMode(this, &SValidatorsWidget::GetSortMode, Columns[i].Name)
				.InitialSortMode(EColumnSortMode::Ascending)
				.OnSort_Lambda([GroupName, this](EColumnSortPriority::Type InSortPriority, const FName& InColumnId, EColumnSortMode::Type InSortDirection) {
					OnColumnSort(GroupName, InSortPriority, InColumnId, InSortDirection);
				});
		}

		if(Columns[i].bIsFill)
		{
			args.FillWidth(Columns[i].Width);
		}
		else
		{
			args.FixedWidth(Columns[i].Width);
		}

		HeaderRow->AddColumn(args);
	}

	return HeaderRow;
}

class SValidatorNode : public SMultiColumnTableRow<TWeakPtr<const FValidatorBase>>
{
public:
	SLATE_BEGIN_ARGS(SValidatorNode) {}
		SLATE_ARGUMENT(SValidatorsWidget*, ParentWidget)
		SLATE_ARGUMENT(FModelInterface*, ModelInterface)
		SLATE_ARGUMENT(bool, IsRelevantToCL)
		SLATE_EVENT(FOnViewValidatorLog, ViewLogCallback)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTable, TWeakPtr<const FValidatorBase> InNode)
	{
		ModelInterface = InArgs._ModelInterface;
		ParentWidget = InArgs._ParentWidget;
		bIsRelevantToCL = InArgs._IsRelevantToCL;
		Node = InNode;
		ViewLogCallback = InArgs._ViewLogCallback;
		Options = TMap<TSharedPtr<FString>, TArray<TSharedPtr<FString>>>();
		for(const TPair<FString, TMap<FString, FString>>& Pair : Node.Pin()->GetValidatorOptions())
		{
			TArray<TSharedPtr<FString>> Values;
			for (const TPair<FString, FString>& Value : Pair.Value)
			{
				Values.Add(MakeShared<FString>(Value.Key));
			}

			Options.Add(MakeShared<FString>(Pair.Key), Values);
		}

		SMultiColumnTableRow<TWeakPtr<const FValidatorBase>>::Construct(
			FSuperRowType::FArguments()
			.Style(&FAppStyle::Get().GetWidgetStyle<FTableRowStyle>("TableView.AlternatingRow"))
			.Padding(1.0f),
			InOwnerTable
		);
	}

	virtual const FSlateBrush* GetBorder() const override
	{
		// STableRow only draws its hovered brush when selection is allowed, and this list uses ESelectionMode::None. Hover is checked before the base
		// class so it still shows if selection is ever enabled.
		if (IsHovered())
		{
			return FAppStyle::Get().GetBrush("ValidatorRow.Hovered");
		}

		return FSuperRowType::GetBorder();
	}

	virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& InColumnName) override
	{
		TSharedRef<SBorder> box = SNew(SBorder)
		.VAlign(EVerticalAlignment::VAlign_Center)
		.BorderImage(FStyleDefaults::GetNoBrush());

		if(InColumnName == ValidatorsColumns::Name)
		{
			const FString NameStr = Node.Pin()->Definition->IsRequired || Node.Pin()->Definition->bRequireCompleteWhenOptional ? Node.Pin()->GetValidatorName() : Node.Pin()->GetValidatorName() + TEXT(" - Optional");
			TSharedRef<STextBlock> Name = SNew(STextBlock)
				.Text(FText::FromString(NameStr))
				.ToolTipText(FText::FromString(Node.Pin()->Definition->ToolTip));

			TSharedRef<SHorizontalBox> Horizontal = SNew(SHorizontalBox);

			Horizontal->AddSlot()
			.VAlign(VAlign_Center)
			.FillWidth(1.0f)
			[
				Name
			];

			if(Options.Num() != 0)
			{
				for (const TPair<TSharedPtr<FString>, TArray<TSharedPtr<FString>>>& OptionItem : Options)
				{
					TSharedRef<STextBlock> ComboContent = SNew(STextBlock)
						.Text_Lambda([this, OptionItem]() {	return FText::FromString(Node.Pin()->GetSelectedOptionKey(*OptionItem.Key));	})
						.Font(FAppStyle::GetFontStyle("SmallFont"))
						.ColorAndOpacity_Lambda([this, OptionItem]
							{
								if (Node.Pin()->GetOptionType(*OptionItem.Key) == EValidatorOptionType::FilePath)
								{
									return IFileManager::Get().FileExists(*Node.Pin()->GetSelectedOptionValue(*OptionItem.Key))
										? FStyleColors::White
										: FStyleColors::Error;
								}

								return FStyleColors::White;
							});

					Horizontal->AddSlot()
					.AutoWidth()
					[
						SNew(SBox)
						.MinDesiredWidth(120)
						[
							SNew(SComboBox<TSharedPtr<FString>>)
							.IsEnabled(OptionItem.Value.Num() > 1)
							.OptionsSource(&OptionItem.Value)
							.OnGenerateWidget_Lambda([this, OptionItem](TSharedPtr<FString> ChoiceEntry)
								{
									return SNew(STextBlock)
										.Text(FText::FromString(*ChoiceEntry))
										.ToolTipText(FText::FromString(Node.Pin()->GetValidatorOptions()[*OptionItem.Key][*ChoiceEntry]))
										.Font(FAppStyle::GetFontStyle("SmallFont"))
										.ColorAndOpacity_Lambda([this, OptionItem, ChoiceEntry]
											{
												if (Node.Pin()->GetOptionType(*OptionItem.Key) == EValidatorOptionType::FilePath)
												{
													return IFileManager::Get().FileExists(*Node.Pin()->GetValidatorOptions()[*OptionItem.Key][*ChoiceEntry])
														? FStyleColors::White
														: FStyleColors::Error;
												}

												return FStyleColors::White;
											});
								})
							.OnSelectionChanged_Lambda([this, OptionItem](TSharedPtr<FString> NewChoice, ESelectInfo::Type SelectType) {
									const_cast<FValidatorBase*>(Node.Pin().Get())->SetSelectedOption(*OptionItem.Key, *NewChoice);
								})
									[
										ComboContent
									]
						]
					];
				}
			}

			TSharedPtr<SWidget> CustomUI;
			if (TSharedPtr<const FValidatorBase> PinnedValidator = Node.Pin())
			{
				CustomUI = PinnedValidator->GetValidatorUI();
				if (CustomUI.IsValid())
				{
					Horizontal->AddSlot()
					.VAlign(VAlign_Center)
					.AutoWidth()
					[
						CustomUI.ToSharedRef()
					];
				}
			}

			if (Options.Num() != 0 || CustomUI.IsValid())
			{
				box->SetContent(Horizontal);
			}
			else
			{
				box->SetContent(Name);
			}

			// The Status column sits far to the right, so repeat the status next to the name as a full-height stripe plus an icon.
			return SNew(SHorizontalBox)
				+SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SBorder)
					.BorderImage(FAppStyle::Get().GetBrush("WhiteBrush"))
					.BorderBackgroundColor_Lambda([this] { return ValidatorStatusDisplay::GetStateColor(*Node.Pin()); })
					.Padding(0.f)
					[
						SNew(SBox)
						.WidthOverride(3.f)
					]
				]
				+SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(5.f, 0.f, 4.f, 0.f)
				[
					SNew(SImage)
					.DesiredSizeOverride(FVector2D(12.f, 12.f))
					.Image_Lambda([this] { return ValidatorStatusDisplay::GetStateIcon(Node.Pin()->GetValidatorState()); })
					.ColorAndOpacity_Lambda([this] { return ValidatorStatusDisplay::GetStateColor(*Node.Pin()); })
				]
				+SHorizontalBox::Slot()
				.FillWidth(1.f)
				[
					box
				];
		}
		else if (InColumnName == ValidatorsColumns::Required)
		{
			FText Text;			
			if (Node.Pin()->Definition->IsRequired)
			{
				Text = FText::FromString(TEXT("Success"));
			}
			else if(Node.Pin()->Definition->bRequireCompleteWhenOptional)
			{
				Text = FText::FromString(TEXT("Complete"));
			}
			else
			{
				Text = FText::FromString(TEXT("Optional"));
			}

			box->SetContent(
				SNew(STextBlock)
				.Text(Text)
			);
		}
		else if(InColumnName == ValidatorsColumns::Status)
		{
			box->SetContent(
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "InvisibleButton")
				.IsFocusable(false)
				.ToolTipText(FText::FromString(TEXT("View Log")))
				.OnClicked_Lambda([this] {	ViewLogCallback.ExecuteIfBound(Node.Pin()); return FReply::Handled();	})
				[
					SNew(STextBlock)
					.Cursor(EMouseCursor::Hand)
					.Text_Lambda([this]() { return FText::FromString(Node.Pin()->GetStatusText()); })
					.ColorAndOpacity_Lambda([this] { return ValidatorStatusDisplay::GetStateColor(*Node.Pin()); })
				]
			);
		}
		else if(InColumnName == ValidatorsColumns::Actions)
		{
			box->SetContent(
				SNew(SHorizontalBox)+SHorizontalBox::Slot()
				.Padding(3,0,0,0)
				[
					SNew(SButton)
					.IsEnabled_Lambda([this]() {return (!Node.Pin()->GetIsRunningOrQueued() || Node.Pin()->Definition->bCanBeStoppedByUser) && ModelInterface->GetInputEnabled() && Node.Pin()->GetValidatorState() != EValidationStates::Disabled && bIsRelevantToCL; })
					.HAlign(EHorizontalAlignment::HAlign_Center)
					.VAlign(EVerticalAlignment::VAlign_Center)
					.ToolTipText_Lambda([this]
					{
						if (Node.Pin()->GetIsRunningOrQueued())
						{
							return FText::FromString(Node.Pin()->Definition->bCanBeStoppedByUser ? TEXT("Stops this validator.") : TEXT("Stopping this validator is disabled"));
						}
						else
						{
							return FText::FromString(TEXT("Runs this validator. To force run, hold CTRL."));
						}
					})						
					.OnClicked_Lambda([this]()
					{
						if (Node.Pin()->GetIsRunningOrQueued())
						{
							ModelInterface->CancelValidations(Node.Pin()->GetValidatorNameId(), true);
						}
						else
						{
							ModelInterface->ValidateSingle(Node.Pin()->GetValidatorNameId(), FSlateApplication::Get().GetModifierKeys().IsControlDown());
						}
						return FReply::Handled();
					})
					[
						SNew(STextBlock)
						.Justification(ETextJustify::Center)
						.Text_Lambda([this]() 
						{ 
							if (Node.Pin()->GetIsRunningOrQueued())
							{
								return FText::FromString("Stop");
							}
							else
							{
								if(FSlateApplication::Get().GetModifierKeys().IsControlDown())
								{
									return FText::FromString("Force Run");
								}
								else
								{
									return FText::FromString("Run");
								}
							}
						})
						.Font(FAppStyle::Get().GetFontStyle("SmallFont"))
					]
				]
				+SHorizontalBox::Slot()
				.Padding(3, 0, 3, 0)
				[
					SNew(SButton)
					.IsEnabled_Lambda([this] { return Node.Pin()->Definition->bCanBeDisabledByUser && ModelInterface->GetInputEnabled(); })
					.HAlign(EHorizontalAlignment::HAlign_Center)
					.VAlign(EVerticalAlignment::VAlign_Center)
					.OnClicked_Lambda([this]() 
					{
						if (Node.Pin()->Definition->bIsDisabled)
						{
							ModelInterface->ToggleValidator(Node.Pin()->GetValidatorNameId());
							ParentWidget->ReevaluateValidatorSection();
							return FReply::Handled();
						}

						bool bConfirmed = ParentWidget->bDontShowDisablePopup;

						if (!bConfirmed)
						{
							FText Title = FText::FromString(FString::Printf(TEXT("Disable %s"), *Node.Pin()->GetValidatorName()));
							FText MessageBody = FText::FromString(FString::Printf(TEXT("You are <RichTextBlock.TextHighlight>disabling %s.</>\n\nThis means some potentially necessary checks may not be performed, and %s will be recorded in this CL as <RichTextBlock.Red>DISABLED</>.\n\nIf this CL causes breakages you will be asked to provide justifications for having disabled validations.\n"), *Node.Pin()->GetValidatorName(), *Node.Pin()->GetValidatorName()));

							TSharedRef<SWidget> AdditionalContent = 
								SNew(SCheckBox)
								.OnCheckStateChanged_Lambda([this](ECheckBoxState InChkState) { ParentWidget->bDontShowDisablePopup = InChkState == ECheckBoxState::Checked; })
								[
									SNew(STextBlock)
									.Text(FText::FromString(TEXT("Don't show again in this submit tool instance")))
								];

							bConfirmed = ModelInterface->GetServiceProvider()->GetService<IDialogService>()->ShowConfirmDialog(Title, MessageBody, AdditionalContent) == EDialogFactoryResult::Confirm;
						}

						if (bConfirmed)
						{
							ModelInterface->ToggleValidator(Node.Pin()->GetValidatorNameId());
							ParentWidget->ReevaluateValidatorSection();
						}						

						return FReply::Handled();
					})
					[
						SNew(STextBlock)
						.Justification(ETextJustify::Center)
						.Text_Lambda([this]{ return Node.Pin()->Definition->bIsDisabled ? FText::FromString("Enable") : FText::FromString("Disable"); })
						.Font(FAppStyle::Get().GetFontStyle("SmallFont"))
					]

				]);	
		}

		return box;
	}


	TMap<TSharedPtr<FString>, TArray<TSharedPtr<FString>>> Options;

	TWeakPtr<const FValidatorBase> Node;
	FModelInterface* ModelInterface;
	SValidatorsWidget* ParentWidget;
	bool bIsRelevantToCL = false;
	FOnViewValidatorLog ViewLogCallback;
};

TSharedRef<ITableRow> SValidatorsWidget::GenerateRow(TWeakPtr<const FValidatorBase> InItem, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(SValidatorNode, OwnerTable, InItem)
		.ParentWidget(this)
		.ModelInterface(ModelInterface)
		.IsRelevantToCL(InItem.Pin()->GetState() != EValidationStates::Not_Applicable)
		.ViewLogCallback(OnViewLog);
}

void SValidatorsWidget::OnColumnSort(const FName& GroupName, EColumnSortPriority::Type InSortPriority, const FName& InColumnId, EColumnSortMode::Type InSortDirection)
{
	// Clicking a column that is already sorted descending clears the sort and returns the list to state ordering.
	if (SortBySection == GroupName && SortByColumn == InColumnId && SortMode == EColumnSortMode::Descending)
	{
		SortBySection = NAME_None;
		SortByColumn = NAME_None;
		SortMode = EColumnSortMode::None;
		RefreshSortedSections();
		return;
	}

	SortMode = InSortDirection;
	SortByColumn = InColumnId;
	SortBySection = GroupName;

	for (const FValidatorColumn& Column : Columns)
	{
		if(!Column.Name.IsEqual(InColumnId))
		{
			continue;
		}

		if(Column.SortingFunc == nullptr)
		{
			break;
		}

		// Sort both ways rather than reversing, because the list starts in state order rather than column order.
		if(InSortDirection == EColumnSortMode::Ascending)
		{
			Algo::SortBy(Validators[GroupName], Column.SortingFunc);
		}
		else
		{
			Algo::SortBy(Validators[GroupName], Column.SortingFunc, TGreater<>());
		}

		break;
	}

	if (const TSharedPtr<SListView<TWeakPtr<const FValidatorBase>>>* SectionListView = SectionListViews.Find(GroupName))
	{
		if (SectionListView->IsValid())
		{
			(*SectionListView)->RequestListRefresh();
		}
	}
	LastStateSignature = ComputeStateSignature();
}

EColumnSortMode::Type SValidatorsWidget::GetSortMode(const FName ColumnId) const
{
	if(ColumnId == SortByColumn)
	{
		return SortMode;
	}

	return EColumnSortMode::None;
}

#undef LOCTEXT_NAMESPACE
