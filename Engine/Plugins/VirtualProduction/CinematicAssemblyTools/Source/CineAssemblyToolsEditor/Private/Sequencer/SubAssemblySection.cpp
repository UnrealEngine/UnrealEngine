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

float FSubAssemblySection::GetSectionHeight(const UE::Sequencer::FViewDensityInfo& ViewDensity) const
{
	static constexpr float ShotSectionHeight = 98.0f;
	static constexpr float SubsequenceSectionHeight = 50.0f;

	return MovieSceneSubAssemblySection->IsCinematicShotSection() ? ShotSectionHeight : SubsequenceSectionHeight;
}

TSharedRef<SWidget> FSubAssemblySection::GenerateSectionWidget()
{
	const FMargin SectionTextPadding = (MovieSceneSubAssemblySection->IsCinematicShotSection()) ? FMargin(0.0f, 12.0f, 0.0f, 0.0f) : FMargin(0.0f, 2.0f, 0.0f, 0.0f);
	const FMargin OriginTextPadding = (MovieSceneSubAssemblySection->IsCinematicShotSection()) ? FMargin(0.0f, 15.0f, 0.0f, 0.0f) : FMargin(0.0f, 5.0f, 0.0f, 0.0f);

	return SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Top)
			.Padding(SectionTextPadding)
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
			.Padding(OriginTextPadding)
			[
				SNew(STextBlock)
					.Text(this, &FSubAssemblySection::GetOriginText)
					.Font(FCoreStyle::GetDefaultFontStyle("Italic", 10))
			]
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(FMargin(8.0f, 2.0f, 0.0f, 0.0f))
		[
			SNew(STextBlock)
				.Text(this, &FSubAssemblySection::GetLabelText)
				.Visibility(this, &FSubAssemblySection::GetLabelVisibility)
				.Font(FCoreStyle::GetDefaultFontStyle("Italic", 10))
		];
}

int32 FSubAssemblySection::OnPaintSection(FSequencerSectionPainter& InPainter) const
{
	InPainter.LayerId = InPainter.PaintSectionBackground();

	// Draw the film border used by shot tracks
	if (MovieSceneSubAssemblySection->IsCinematicShotSection())
	{
		static const FSlateBrush* FilmBorder = FAppStyle::GetBrush("Sequencer.Section.FilmBorder");

		FVector2D LocalHeaderSize = InPainter.HeaderGeometry.GetLocalSize();

		FSlateDrawElement::MakeBox(
			InPainter.DrawElements,
			InPainter.LayerId++,
			InPainter.SectionGeometry.ToPaintGeometry(FVector2D(LocalHeaderSize.X - 2.f, 7.f), FSlateLayoutTransform(FVector2D(1.f, 4.f))),
			FilmBorder,
			InPainter.bParentEnabled ? ESlateDrawEffect::None : ESlateDrawEffect::DisabledEffect
		);

		FSlateDrawElement::MakeBox(
			InPainter.DrawElements,
			InPainter.LayerId++,
			InPainter.SectionGeometry.ToPaintGeometry(FVector2D(LocalHeaderSize.X - 2.f, 7.f), FSlateLayoutTransform(FVector2D(1.f, LocalHeaderSize.Y - 11.f))),
			FilmBorder,
			InPainter.bParentEnabled ? ESlateDrawEffect::None : ESlateDrawEffect::DisabledEffect
		);
	}

	return InPainter.LayerId;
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
		return MovieSceneSubAssemblySection->GetSequenceName();
	}

	return MovieSceneSubAssemblySection->GetSequence() ? MovieSceneSubAssemblySection->GetSequence()->GetDisplayName() : FText::GetEmpty();
}

void FSubAssemblySection::SetSectionText(const FText& InText, ETextCommit::Type InCommitType)
{
	MovieSceneSubAssemblySection->Modify();
	if (MovieSceneSubAssemblySection->IsTemplateSection())
	{
		MovieSceneSubAssemblySection->SetSequenceName(InText);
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

FText FSubAssemblySection::GetLabelText() const
{
	// Labels are only meaningful for template sections (reference sections reuse an existing sequence).
	if (MovieSceneSubAssemblySection && MovieSceneSubAssemblySection->IsTemplateSection() && !MovieSceneSubAssemblySection->Label.IsNone())
	{
		return FText::Format(LOCTEXT("LabelText", "[{0}]"), FText::FromName(MovieSceneSubAssemblySection->Label));
	}
	return FText::GetEmpty();
}

EVisibility FSubAssemblySection::GetLabelVisibility() const
{
	const bool bHasTemplateLabel = MovieSceneSubAssemblySection && MovieSceneSubAssemblySection->IsTemplateSection() && !MovieSceneSubAssemblySection->Label.IsNone();
	return bHasTemplateLabel ? EVisibility::Visible : EVisibility::Collapsed;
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