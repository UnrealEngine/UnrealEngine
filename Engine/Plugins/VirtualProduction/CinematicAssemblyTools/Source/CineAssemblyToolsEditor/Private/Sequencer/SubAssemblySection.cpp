// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubAssemblySection.h"

#include "CineAssembly.h"

#define LOCTEXT_NAMESPACE "CineAssemblySchemaSubSection"

FSubAssemblySection::FSubAssemblySection(TSharedPtr<ISequencer> InSequencer, UMovieSceneSubSection& InSectionObject)
	: TSubSectionMixin(InSequencer, *CastChecked<UMovieSceneSubSection>(&InSectionObject))
	, SectionObject(InSectionObject)
{
	// If the Section's Sequence is owned by a Schema, then this section represents a template for a new sequence, not a reference to an existing one
	if (UMovieSceneSequence* Sequence = SectionObject.GetSequence())
	{
		if (Sequence->GetTypedOuter<UCineAssemblySchema>())
		{
			bIsTemplateSection = true;
		}
		else
		{
			bIsTemplateSection = false;
		}
	}
}

UMovieSceneSection* FSubAssemblySection::GetSectionObject()
{
	return &SectionObject;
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
				.IsReadOnly(!bIsTemplateSection)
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

int32 FSubAssemblySection::OnPaintSection(FSequencerSectionPainter& InPainter) const
{
	TSubSectionMixin<>::OnPaintSection(InPainter);

	// Add a specific tint to Template Sections to more easily distinguish them from Reference Sections
	if (bIsTemplateSection)
	{
		const FColor CineAssemblyAssetColor = FColor(229, 45, 113);
		return InPainter.PaintSectionBackground(CineAssemblyAssetColor);
	}

	return InPainter.PaintSectionBackground();
}

FReply FSubAssemblySection::OnSectionDoubleClicked(const FGeometry& SectionGeometry, const FPointerEvent& MouseEvent)
{
	// TODO: Check the geometry to determine what double clicking should do.
	// If double clicking on the Naming Token Textbox, it should allow the user to rename the section.
	// If double clicking anywhere else, and the Section's sequence is a "Schema Template", then it should open that Schema in a separate window.

	if (bIsTemplateSection && (SectionObject.GetSequence() != nullptr))
	{
		EditableTextBlock->EnterEditingMode();
	}

	return FReply::Handled();
}

FText FSubAssemblySection::GetSectionText() const
{
	UMovieSceneSequence* Sequence = SectionObject.GetSequence();
	if (!Sequence)
	{
		return FText::GetEmpty();
	}

	if (bIsTemplateSection)
	{
		// Template sections will display the (potentially tokenized) name of the assembly template
		if (UCineAssembly* CineAssembly = Cast<UCineAssembly>(Sequence))
		{
			return FText::FromString(CineAssembly->AssemblyName.Template);
		}
	}

	// Reference sections simply display the name of the referenced sequence
	return Sequence->GetDisplayName();
}

void FSubAssemblySection::SetSectionText(const FText& InText, ETextCommit::Type InCommitType)
{
	if (UCineAssembly* CineAssembly = Cast<UCineAssembly>(SectionObject.GetSequence()))
	{
		CineAssembly->AssemblyName.Template = InText.ToString();
	}
}

FText FSubAssemblySection::GetOriginText() const
{
	if (bIsTemplateSection)
	{
		// The origin text of a template section indicates the name of the original sequence that was used as the template
		if (UCineAssembly* CineAssembly = Cast<UCineAssembly>(SectionObject.GetSequence()))
		{
			FText TemplateOriginText = CineAssembly->AssemblyName.Resolved;
			if (!TemplateOriginText.IsEmpty())
			{
				return FText::Format(LOCTEXT("TemplateOriginText", "from {0}"), TemplateOriginText);
			}
		}
		return FText::GetEmpty();
	}

	// The origin text of a reference section simply indicates to the user that the sequence is a reference
	return LOCTEXT("ReferenceText", "Reference");
}

#undef LOCTEXT_NAMESPACE
