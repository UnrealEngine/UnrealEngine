// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SSubsonicCollectionReferencePicker.h"

#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "Modules/ModuleManager.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "SubsonicEditorSubsystem.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionObjects.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "SubsonicCollectionReferencePicker"

namespace UE::Subsonic::Editor
{
	namespace CollectionReferencePickerPrivate
	{
		FText MakeCountsText(int32 EventCount, int32 ParameterCount)
		{
			return FText::Format(
				LOCTEXT("CandidateCounts", "{0} {0}|plural(one=event,other=events), {1} {1}|plural(one=variable,other=variables)"),
				EventCount,
				ParameterCount);
		}
	} // CollectionReferencePickerPrivate

	void SSubsonicCollectionReferencePicker::Construct(const FArguments& InArgs, USubsonicEventCollection& InEditingCollection)
	{
		OnCollectionPicked = InArgs._OnCollectionPicked;

		EditingCollection = &InEditingCollection;
		EditingPath = FSoftObjectPath(&InEditingCollection);

		if (USubsonicEditorSubsystem* EditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<USubsonicEditorSubsystem>() : nullptr)
		{
			RegistryChangedHandle = EditorSubsystem->GetOnCollectionRegistryChangedDelegate().AddSP(this, &SSubsonicCollectionReferencePicker::BuildCandidates);
		}

		ChildSlot
		[
			SNew(SBox)
			.WidthOverride(280.0f)
			.MaxDesiredHeight(300.0f)
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::Get().GetBrush("Menu.Background"))
				.Padding(2.0f)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(8.0f, 6.0f, 8.0f, 2.0f)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("PickerHeader", "Add Collection"))
						.TextStyle(FAppStyle::Get(), "SmallText")
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(6.0f, 2.0f)
					[
						SAssignNew(SearchBox, SSearchBox)
						.HintText(LOCTEXT("PickerSearchHint", "Search collections"))
						.OnTextChanged(this, &SSubsonicCollectionReferencePicker::OnFilterTextChanged)
					]
					+ SVerticalBox::Slot()
					.FillHeight(1.0f)
					.Padding(2.0f)
					[
						SAssignNew(ListView, SListView<TSharedPtr<FCandidate>>)
						.ListItemsSource(&FilteredCandidates)
						.SelectionMode(ESelectionMode::Single)
						.OnGenerateRow(this, &SSubsonicCollectionReferencePicker::OnGenerateRow)
						.OnMouseButtonClick(this, &SSubsonicCollectionReferencePicker::OnCandidateClicked)
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.HAlign(HAlign_Center)
					.Padding(8.0f, 6.0f)
					[
						SNew(STextBlock)
						.Text_Lambda([this]()
						{
							return Candidates.IsEmpty()
								? LOCTEXT("NoCollectionsAvailable", "No collections available")
								: LOCTEXT("NoCandidateResults", "No results");
						})
						.ColorAndOpacity(FStyleColors::Foreground)
						.Visibility_Lambda([this]()
						{
							return FilteredCandidates.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed;
						})
					]
				]
			]
		];

		BuildCandidates();

		// Grab keyboard focus on the next frame, once the menu is shown, so typing filters immediately.
		RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateSP(this, &SSubsonicCollectionReferencePicker::FocusSearchBox));
	}

	SSubsonicCollectionReferencePicker::~SSubsonicCollectionReferencePicker()
	{
		if (USubsonicEditorSubsystem* EditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<USubsonicEditorSubsystem>() : nullptr)
		{
			EditorSubsystem->GetOnCollectionRegistryChangedDelegate().Remove(RegistryChangedHandle);
		}
	}

	void SSubsonicCollectionReferencePicker::ApplyFilter()
	{
		FilteredCandidates.Reset();
		for (const TSharedPtr<FCandidate>& Candidate : Candidates)
		{
			if (FilterText.IsEmpty() || Candidate->Path.GetAssetName().Contains(FilterText))
			{
				FilteredCandidates.Add(Candidate);
			}
		}

		if (ListView.IsValid())
		{
			ListView->RequestListRefresh();
		}
	}

	void SSubsonicCollectionReferencePicker::BuildCandidates()
	{
		Candidates.Reset();
		ExistingReferences.Reset();

		const USubsonicEventCollection* Collection = EditingCollection.Get();
		if (!Collection)
		{
			ApplyFilter();
			return;
		}

		Collection->GetDefinition().IterateReferencedCollectionObjects([this](UObject& ReferenceObject)
		{
			ExistingReferences.Add(FSoftObjectPath(&ReferenceObject));
		});

		IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
		FARFilter Filter;
		Filter.ClassPaths.Add(USubsonicEventCollection::StaticClass()->GetClassPathName());

		TArray<FAssetData> CollectionAssets;
		AssetRegistry.GetAssets(Filter, CollectionAssets);

		const USubsonicEditorSubsystem* EditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<USubsonicEditorSubsystem>() : nullptr;
		for (const FAssetData& AssetData : CollectionAssets)
		{
			const FSoftObjectPath CandidatePath = AssetData.GetSoftObjectPath();
			if (CandidatePath == EditingPath || ExistingReferences.Contains(CandidatePath) || WouldCloseCycle(CandidatePath))
			{
				continue;
			}

			TSharedRef<FCandidate> Candidate = MakeShared<FCandidate>();
			Candidate->Path = CandidatePath;
			Candidate->Name = FText::FromString(CandidatePath.GetAssetName());
			if (const FSubsonicCollectionRegistryEntry* Entry = EditorSubsystem ? EditorSubsystem->FindCollection(CandidatePath) : nullptr)
			{
				Candidate->EventCount = Entry->LocalEvents.Num();
				Candidate->ParameterCount = Entry->LocalParameters.Num();
			}
			Candidates.Add(MoveTemp(Candidate));
		}

		Candidates.Sort([](const TSharedPtr<FCandidate>& Left, const TSharedPtr<FCandidate>& Right)
		{
			return Left->Path.GetAssetName() < Right->Path.GetAssetName();
		});

		ApplyFilter();
	}

	EActiveTimerReturnType SSubsonicCollectionReferencePicker::FocusSearchBox(double InCurrentTime, float InDeltaTime)
	{
		if (SearchBox.IsValid())
		{
			FSlateApplication::Get().SetKeyboardFocus(SearchBox, EFocusCause::SetDirectly);
		}
		return EActiveTimerReturnType::Stop;
	}

	void SSubsonicCollectionReferencePicker::OnCandidateClicked(TSharedPtr<FCandidate> Candidate)
	{
		if (Candidate.IsValid())
		{
			OnCollectionPicked.ExecuteIfBound(Candidate->Path);
			FSlateApplication::Get().DismissAllMenus();
		}
	}

	void SSubsonicCollectionReferencePicker::OnFilterTextChanged(const FText& InText)
	{
		FilterText = InText.ToString();
		ApplyFilter();
	}

	TSharedRef<ITableRow> SSubsonicCollectionReferencePicker::OnGenerateRow(TSharedPtr<FCandidate> Candidate, const TSharedRef<STableViewBase>& OwnerTable)
	{
		TSharedRef<STableRow<TSharedPtr<FCandidate>>> Row = SNew(STableRow<TSharedPtr<FCandidate>>, OwnerTable)
			.Padding(FMargin(6.0f, 3.0f));

		if (!Candidate.IsValid())
		{
			return Row;
		}

		Row->SetToolTipText(FText::FromString(Candidate->Path.ToString()));
		Row->SetContent(
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(STextBlock)
				.Text(Candidate->Name)
				.Font(FAppStyle::Get().GetFontStyle("NormalFontBold"))
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(STextBlock)
				.Text(CollectionReferencePickerPrivate::MakeCountsText(Candidate->EventCount, Candidate->ParameterCount))
				.TextStyle(FAppStyle::Get(), "SmallText")
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]);

		return Row;
	}

	bool SSubsonicCollectionReferencePicker::WouldCloseCycle(const FSoftObjectPath& Candidate) const
	{
		if (Candidate == EditingPath)
		{
			return true;
		}

		const USubsonicEditorSubsystem* EditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<USubsonicEditorSubsystem>() : nullptr;
		if (!EditorSubsystem)
		{
			return false;
		}

		// Walk up from the candidate. A collection absent from the registry has no recorded parents and
		// correctly behaves as a root that reaches nothing.
		TSet<FSoftObjectPath> Visited;
		TArray<FSoftObjectPath> Stack;
		Stack.Add(Candidate);
		while (!Stack.IsEmpty())
		{
			const FSoftObjectPath Current = Stack.Pop();
			if (Current == EditingPath)
			{
				return true;
			}
			if (Visited.Contains(Current))
			{
				continue;
			}
			Visited.Add(Current);

			if (const FSubsonicCollectionRegistryEntry* Entry = EditorSubsystem->FindCollection(Current))
			{
				Stack.Append(Entry->Parents);
			}
		}

		return false;
	}
} // namespace UE::Subsonic::Editor

#undef LOCTEXT_NAMESPACE
