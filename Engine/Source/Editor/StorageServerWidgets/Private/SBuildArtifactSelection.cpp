// Copyright Epic Games, Inc. All Rights Reserved.

#include "SBuildArtifactSelection.h"

#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Styling/StyleColors.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Text/STextBlock.h"
#include "ZenServiceInstanceManager.h"
#include <atomic>

#define LOCTEXT_NAMESPACE "StorageServerBuild"

namespace UE::BuildArtifactSelection::Internal
{
	namespace FBuildArtifactIds
	{
		const FName ColSelected = TEXT("Selected");
		const FName ColName = TEXT("Name");
	}
}

void SBuildArtifactSelection::Construct(const FArguments& InArgs)
{
	using namespace UE::BuildSelection::Internal;
	const FSlateColor TitleColor = FStyleColors::AccentWhite;
	const FSlateFontInfo TitleFont = FCoreStyle::GetDefaultFontStyle("Bold", 10);

	if (FString PastConfiguration; ReadSetting(TEXT("Configuration"), PastConfiguration))
	{
		SelectedConfiguration = MakeShared<FString>(MoveTemp(PastConfiguration));
	}

	this->ChildSlot
	[
		SNew(SVerticalBox)
		+SVerticalBox::Slot()
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Top)
		.AutoHeight()
		[
			SNew(SHorizontalBox)
			+SHorizontalBox::Slot()
			.HAlign(HAlign_Left)
			.VAlign(VAlign_Center)
			.AutoWidth()
			[
				SNew(STextBlock)
					.ColorAndOpacity(TitleColor)
					.Font(TitleFont)
					.Text(LOCTEXT("BuildArtifactSelection_AvailableBuilds", "Available Builds"))
			]
			+SHorizontalBox::Slot()
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Center)
			.Padding(0, 0, 0, 0)
			[
				SAssignNew(SelectedGroupArtifactHeaderGrid, SGridPanel)
			]
		]

		+ SVerticalBox::Slot()
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Top)
		.AutoHeight()
		[
			SAssignNew(SelectedGroupArtifactGrid, SGridPanel)
		]
	];
}

bool SBuildArtifactSelection::HasArtifactConfigurations() const
{
	return !ArtifactConfigurationSet.IsEmpty();
}

TSharedPtr<FString> SBuildArtifactSelection::GetSelectedConfiguration() const
{
	return SelectedConfiguration;
}

const TArray<FString>& SBuildArtifactSelection::GetSelectedArtifacts() const
{
	return SelectedArtifacts;
}

void SBuildArtifactSelection::SetAvailableConfigurations(
	TSet<FString>&& InArtifactConfigurationSet,
	TMultiMap<FString, FString>&& InArtifactNameMap
)
{
	using namespace UE::BuildSelection::Internal;
	ArtifactConfigurationSet = MoveTemp(InArtifactConfigurationSet);
	ArtifactNameMap = MoveTemp(InArtifactNameMap);

	ArtifactConfigurationSet.StableSort(TLess());
	ArtifactNameMap.ValueStableSort(TLess());

	ArtifactConfigurationList.Empty();
	if (ArtifactConfigurationSet.Num() > 1)
	{
		ArtifactConfigurationList.Add(MakeShared<FString>(TEXT("All")));
	}
	for (const FString& ArtifactConfiguration : ArtifactConfigurationSet)
	{
		ArtifactConfigurationList.Add(MakeShared<FString>(ArtifactConfiguration));
	}
	if (!ArtifactConfigurationList.IsEmpty())
	{
		ConformSelection(SelectedConfiguration, ArtifactConfigurationList);
	}

	if (!ArtifactConfigurationList.IsEmpty())
	{
		WriteSetting(TEXT("Configuration"), SelectedConfiguration ? **SelectedConfiguration : TEXT(""));
	}
}

void SBuildArtifactSelection::Refresh(const TMap<FString, UE::BuildSelection::Internal::FArtifact>* InNamedArtifacts, FCbObjectId InHighlightBuildId)
{
	using namespace UE::BuildSelection::Internal;

	HighlightedBuildId = InHighlightBuildId;
	if (InNamedArtifacts)
	{
		NamedArtifacts = *InNamedArtifacts;
	}
	else
	{
		NamedArtifacts.Empty();
	}

	for (const TPair<FString, FArtifact>& NameArtifactPair : NamedArtifacts)
	{
		if (NameArtifactPair.Value.BuildRecord.BuildId == HighlightedBuildId)
		{
			SelectedArtifacts.AddUnique(NameArtifactPair.Key);
		}
	}

	RebuildSelectedGroupArtifactHeader();
	RebuildSelectedGroupArtifactContents();
}

void SBuildArtifactSelection::RebuildSelectedGroupArtifactHeader()
{
	if (!SelectedGroupArtifactHeaderGrid)
	{
		return;
	}

	SelectedGroupArtifactHeaderGrid->ClearChildren();
	if (ArtifactConfigurationSet.IsEmpty())
	{
		return;
	}

	SelectedGroupArtifactHeaderGrid->AddSlot(0, 0)
		.Padding(10,0,2,0)
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Justification(ETextJustify::Right)
			.Text(LOCTEXT("BuildSelection_Configuration", "Configuration:"))
		];

	SelectedGroupArtifactHeaderGrid->AddSlot(1, 0)
		.Padding(0,0,0,0)
		.VAlign(VAlign_Center)
		[
			SNew(SComboBox<TSharedPtr<FString>>)
			.OptionsSource(&ArtifactConfigurationList)
			.OnSelectionChanged_Lambda([this](TSharedPtr<FString> NewSelectedConfiguration, ESelectInfo::Type SelectInfo)
			{
				if (NewSelectedConfiguration.IsValid() && *NewSelectedConfiguration != *SelectedConfiguration)
				{
					SetSelectedConfiguration(NewSelectedConfiguration);
					RebuildSelectedGroupArtifactContents();
				}
			})
			.OnGenerateWidget_Lambda([this](TSharedPtr<FString> Item)
				{
					return SNew(STextBlock)
						.Text(FText::FromString(*Item));
				})
			[
				SNew(STextBlock)
					.Text_Lambda([this]()
					{
						return FText::FromString(SelectedConfiguration ? **SelectedConfiguration : TEXT(""));
					})
			]
		];
}

void SBuildArtifactSelection::RebuildSelectedGroupArtifactContents()
{
	using namespace UE::BuildSelection::Internal;

	if (!SelectedGroupArtifactGrid)
	{
		return;
	}

	SelectedGroupArtifactGrid->ClearChildren();

	int32 Row = 0;
	int32 Column = 0;
	TArray<FString> ArtifactNames;
	const bool bPresentConsistentArtifactNameSet = false;
	if (bPresentConsistentArtifactNameSet)
	{
		if (!SelectedConfiguration || ArtifactConfigurationSet.IsEmpty())
		{
			ArtifactNameMap.GenerateValueArray(ArtifactNames);
		}
		else if (*SelectedConfiguration == TEXT("All"))
		{
			for (const TPair<FString, FString>& ArtifactNamePair : ArtifactNameMap)
			{
				ArtifactNames.AddUnique(ArtifactNamePair.Value);
			}
			ArtifactNames.StableSort(TLess());
		}
		else
		{
			ArtifactNameMap.MultiFind(*SelectedConfiguration, ArtifactNames);
		}
	}
	else
	{
		if (!SelectedConfiguration || ArtifactConfigurationSet.IsEmpty() || *SelectedConfiguration == TEXT("All"))
		{
			NamedArtifacts.GenerateKeyArray(ArtifactNames);
		}
		else
		{
			FName SelectedConfigurationName(*SelectedConfiguration);
			for (const TPair<FString, FArtifact>& NameArtifactPair : NamedArtifacts)
			{
				if ((NameArtifactPair.Value.BuildRecord.BuildId == HighlightedBuildId) ||
					NameArtifactPair.Value.Configurations.Contains(SelectedConfigurationName))
				{
					ArtifactNames.Add(NameArtifactPair.Key);
				}
			}
		}
		ArtifactNames.StableSort(TLess());
	}

	const int32 TotalListCount = ArtifactNames.Num();
	// Heuristic for choosing grid rows when laying out rows and columns for the quantity of platforms
	const int32 MaxRows = FMath::Max(4, FMath::FloorToInt32(FMath::Pow(float(TotalListCount), 0.7)));

	auto IsBuildGroupArtifactEnabled = [this] (const FString& ArtifactName)
	{
		const FArtifact* Artifact = NamedArtifacts.Find(*ArtifactName);
		if (!Artifact)
		{
			return false;
		}
		if (Artifact->BuildRecord.BuildId == HighlightedBuildId)
		{
			return true;
		}
		if (ArtifactConfigurationSet.IsEmpty() || !SelectedConfiguration || *SelectedConfiguration == TEXT("All"))
		{
			return true;
		}
		if (*SelectedConfiguration == TEXT("None"))
		{
			return Artifact->Configurations.IsEmpty();
		}
		return Artifact->Configurations.Contains(FName(*SelectedConfiguration));
	};
	const FSlateFontInfo RegularFont = FCoreStyle::GetDefaultFontStyle("Regular", 10);
	const FSlateFontInfo HighlightFont = FCoreStyle::GetDefaultFontStyle("Bold", 10);

	for (const FString& ArtifactName : ArtifactNames)
	{
		TSharedPtr<SCheckBox> CurrentCheckbox;
		SelectedGroupArtifactGrid->AddSlot(Column, Row)
			.Padding(0,0,0,2)
			[
				SNew(SHorizontalBox)
				.IsEnabled_Lambda([this, ArtifactName, IsBuildGroupArtifactEnabled]
				{
					return IsBuildGroupArtifactEnabled(ArtifactName);
				})
				+SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SAssignNew(CurrentCheckbox, SCheckBox)
					.IsChecked_Lambda([this, ArtifactName, IsBuildGroupArtifactEnabled]
					{
						bool bIsChecked = IsBuildGroupArtifactEnabled(ArtifactName) && SelectedArtifacts.Contains(ArtifactName);
						return bIsChecked ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
					})
					.OnCheckStateChanged_Lambda([this, ArtifactName](ECheckBoxState InNewState)
					{
						if (InNewState == ECheckBoxState::Checked)
						{
							SelectedArtifacts.AddUnique(ArtifactName);
						}
						else if (InNewState == ECheckBoxState::Unchecked)
						{
							SelectedArtifacts.Remove(ArtifactName);
						}
					})
				]
				+SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), "InvisibleButton")
					.IsFocusable(false)

					.OnClicked_Lambda([this, CurrentCheckbox, ArtifactName]()
						{
							ECheckBoxState NewState = ECheckBoxState::Checked;
							if (CurrentCheckbox->IsChecked())
							{
								NewState = ECheckBoxState::Unchecked;
							}
							CurrentCheckbox->SetIsChecked(NewState);
							if (NewState == ECheckBoxState::Checked)
							{
								SelectedArtifacts.AddUnique(ArtifactName);
							}
							else if (NewState == ECheckBoxState::Unchecked)
							{
								SelectedArtifacts.Remove(ArtifactName);
							}
							return FReply::Handled();
						})
					[
						SNew(STextBlock)
						.Justification(ETextJustify::Left)
						.Text(FText::FromString(ArtifactName))
						.Font_Lambda([this, ArtifactName, RegularFont, HighlightFont]
						{
							if (FArtifact* Artifact = NamedArtifacts.Find(ArtifactName))
							{
								if (Artifact->BuildRecord.BuildId == HighlightedBuildId)
								{
									return HighlightFont;
								}
							}
							return RegularFont;
						})
					]
				]
				+SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SButton)
					.ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>("SimpleButton"))
					.ToolTipText(LOCTEXT("BuildSelection_BrowseToBuildUrl", "Browse to build url"))
					.IsEnabled_Lambda([this, ArtifactName, IsBuildGroupArtifactEnabled]
					{
						if (!IsBuildGroupArtifactEnabled(ArtifactName))
						{
							return false;
						}
						if (FArtifact* Artifact = NamedArtifacts.Find(ArtifactName))
						{
							if (FCbFieldView BuildUrlField = Artifact->BuildRecord.Metadata["buildurl"]; BuildUrlField.HasValue() && !BuildUrlField.HasError())
							{
								return true;
							}
						}
						return false;
					})
					.OnClicked_Lambda([this, ArtifactName, IsBuildGroupArtifactEnabled]
					{
						if (!IsBuildGroupArtifactEnabled(ArtifactName))
						{
							return FReply::Unhandled();
						}
						if (FArtifact* Artifact = NamedArtifacts.Find(ArtifactName))
						{
							if (FCbFieldView BuildUrlField = Artifact->BuildRecord.Metadata["buildurl"]; BuildUrlField.HasValue() && !BuildUrlField.HasError())
							{
								FString Url(FUTF8ToTCHAR(BuildUrlField.AsString()));
								FPlatformProcess::LaunchURL(*Url, nullptr, nullptr);
								return FReply::Handled();
							}
						}
						return FReply::Unhandled();
					})
					[
						SNew(SImage)
						.Image(FAppStyle::Get().GetBrush("Zen.BrowserView"))
						.ColorAndOpacity(FSlateColor::UseForeground())
					]
				]
			];

		if (++Row >= MaxRows)
		{
			Column++;
			Row = 0;
		}
	}
}

void SBuildArtifactSelection::SetSelectedConfiguration(const TSharedPtr<FString> InSelectedConfiguration)
{
	using namespace UE::BuildSelection::Internal;

	SelectedConfiguration = InSelectedConfiguration;
	WriteSetting(TEXT("Configuration"), *SelectedConfiguration);
}

#undef LOCTEXT_NAMESPACE
