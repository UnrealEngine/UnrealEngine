// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubAssemblySection.h"

#include "CineAssembly.h"
#include "IDetailsView.h"
#include "MovieSceneSubAssemblySectionCustomization.h"

#define LOCTEXT_NAMESPACE "CineAssemblySchemaSubSection"

FSubAssemblySection::FSubAssemblySection(TSharedPtr<ISequencer> InSequencer, UMovieSceneSubAssemblySection* InSection)
	: TSubSectionMixin(InSequencer, *CastChecked<UMovieSceneSubSection>(InSection))
	, MovieSceneSubAssemblySection(InSection)
{
}

UMovieSceneSection* FSubAssemblySection::GetSectionObject()
{
	return MovieSceneSubAssemblySection;
}

FText FSubAssemblySection::GetSectionTitle() const
{
	// The section text is handled by the Section Widget
	return FText::GetEmpty();
}

TSharedRef<SWidget> FSubAssemblySection::GenerateSectionWidget()
{
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Top)
		.Padding(0.0f, 2.0f, 0.0f, 0.0f)
		[
			// TODO: Validate that the tokenized text could possibly be a valid asset name
			SAssignNew(EditableTextBlock, SNamingTokensEditableTextBox)
				.SupportInlineEdit(true)
				.ShouldEvaluateTokens(false)
				.DisplayTokenIcon(false)
				.DisplayBorderImage(false)
				.Text(this, &FSubAssemblySection::GetSectionText)
				.OnTextCommitted(this, &FSubAssemblySection::SetSectionText)
		]

		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		.Padding(0.0f, 5.0f, 0.0f, 0.0f)
		[
			SNew(STextBlock)
				.Text(this, &FSubAssemblySection::GetOriginText)
				.Font(FCoreStyle::GetDefaultFontStyle("Italic", 10))
		];
}

FReply FSubAssemblySection::OnSectionDoubleClicked(const FGeometry& SectionGeometry, const FPointerEvent& MouseEvent)
{
	// TODO: Check the geometry to determine what double clicking should do.
	// If double clicking on the Naming Token Textbox, it should allow the user to rename the section.
	// If double clicking anywhere else, and the Section's sequence is a "Schema Template", then it should open that Schema in a separate window.
	if (MovieSceneSubAssemblySection->IsTemplateSection())
	{
		EditableTextBlock->EnterEditingMode();
	}

	return FReply::Handled();
}

FText FSubAssemblySection::GetSectionText() const
{
	if (MovieSceneSubAssemblySection->IsTemplateSection())
	{
		return MovieSceneSubAssemblySection->NewSequenceName;
	}

	return MovieSceneSubAssemblySection->GetSequence() ? MovieSceneSubAssemblySection->GetSequence()->GetDisplayName() : FText::GetEmpty();
}

void FSubAssemblySection::SetSectionText(const FText& InText, ETextCommit::Type InCommitType)
{
	if (MovieSceneSubAssemblySection->IsTemplateSection())
	{
		MovieSceneSubAssemblySection->NewSequenceName = InText;
	}
}

FText FSubAssemblySection::GetOriginText() const
{
	if (MovieSceneSubAssemblySection->IsTemplateSection())
	{
		if (UObject* TemplateObject = MovieSceneSubAssemblySection->GetAssemblyTemplate())
		{
			return FText::Format(LOCTEXT("TemplateOriginText", "from {0}"), FText::FromString(TemplateObject->GetName()));
		}
		return FText::GetEmpty();
	}

	// The origin text of a reference section simply indicates to the user that the sequence is a reference
	return LOCTEXT("ReferenceText", "Reference");
}

void FSubAssemblySection::CustomizePropertiesDetailsView(TSharedRef<IDetailsView> DetailsView, const FSequencerSectionPropertyDetailsViewCustomizationParams& InParams) const
{
	DetailsView->RegisterInstancedCustomPropertyLayout(UMovieSceneSubAssemblySection::StaticClass(), FOnGetDetailCustomizationInstance::CreateStatic(&FSubAssemblySectionDetailCustomization::MakeInstance));
}

void FSubAssemblySection::BuildSectionContextMenu(FMenuBuilder& MenuBuilder, const FGuid& ObjectBinding)
{
	MenuBuilder.AddMenuEntry(
		LOCTEXT("RenameAction", "Rename"),
		LOCTEXT("RenameActionTooltip", "Rename the new sequence that will be created from this section"),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateLambda([this]() { EditableTextBlock->EnterEditingMode(); }),
			FCanExecuteAction::CreateLambda([this]() { return MovieSceneSubAssemblySection->IsTemplateSection(); })
		),
		NAME_None,
		EUserInterfaceActionType::None
	);
}

#undef LOCTEXT_NAMESPACE