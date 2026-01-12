// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubAssemblyTrackEditor.h"

#include "CineAssembly.h"
#include "CineAssemblySchema.h"
#include "ContentBrowserModule.h"
#include "IContentBrowserSingleton.h"
#include "MovieSceneSubAssemblyTrack.h"
#include "MovieSceneToolsProjectSettings.h"
#include "MVVM/Extensions/ITrackExtension.h"
#include "MVVM/Selection/Selection.h"
#include "MVVM/Views/ViewUtilities.h"
#include "Sections/MovieSceneSubSection.h"
#include "SequencerSettings.h"
#include "SequencerUtilities.h"
#include "SubAssemblySection.h"
#include "Widgets/Layout/SBox.h"

#define LOCTEXT_NAMESPACE "SubAssemblyTrackEditor"

FSubAssemblyTrackEditor::FSubAssemblyTrackEditor(TSharedRef<ISequencer> InSequencer)
	: FSubTrackEditor(InSequencer)
{
}

TSharedRef<ISequencerTrackEditor> FSubAssemblyTrackEditor::CreateTrackEditor(TSharedRef<ISequencer> OwningSequencer)
{
	return MakeShared<FSubAssemblyTrackEditor>(OwningSequencer);
}

TSubclassOf<UMovieSceneSubTrack> FSubAssemblyTrackEditor::GetSubTrackClass() const
{
	return UMovieSceneSubAssemblyTrack::StaticClass();
}

bool FSubAssemblyTrackEditor::SupportsSequence(UMovieSceneSequence* InSequence) const
{
	// If the focused Sequence that is currently open belongs to a Schema, then we know we are in the Schema Sequencer tool.
	// In this case, CineAssemblies are always supported, and other sequences are supported if they support normal SubTracks
	if (GetFocusedMovieScene()->GetTypedOuter<UCineAssemblySchema>())
	{
		if (InSequence && InSequence->IsA(UCineAssembly::StaticClass()))
		{
			return true;
		}

		ETrackSupport TrackSupported = InSequence ? InSequence->IsTrackSupported(UMovieSceneSubTrack::StaticClass()) : ETrackSupport::NotSupported;
		return TrackSupported == ETrackSupport::Supported;
	}

	// Outside of the Schema Sequencer, SubAssemblyTracks are not supported, and will not appear in the "Add Track" menu
	return false;
}

TSharedRef<ISequencerSection> FSubAssemblyTrackEditor::MakeSectionInterface(UMovieSceneSection& SectionObject, UMovieSceneTrack& Track, FGuid ObjectBinding)
{
	UMovieSceneSubSection* SubSection = Cast<UMovieSceneSubSection>(&SectionObject);
	return MakeShared<FSubAssemblySection>(GetSequencer(), *SubSection);
}

TSharedPtr<SWidget> FSubAssemblyTrackEditor::BuildOutlinerEditWidget(const FGuid& ObjectBinding, UMovieSceneTrack* Track, const FBuildEditWidgetParams& Params)
{
	return UE::Sequencer::MakeAddButton(GetSubTrackName(), FOnGetContent::CreateRaw(this, &FSubAssemblyTrackEditor::BuildAddSubSequenceComboButtonContent, Params.ViewModel.AsWeak()), Params.ViewModel);
}

TSharedRef<SWidget> FSubAssemblyTrackEditor::BuildAddSubSequenceComboButtonContent(UE::Sequencer::TWeakViewModelPtr<UE::Sequencer::FViewModel> WeakViewModel)
{
	using namespace UE::Sequencer;

	TViewModelPtr<FViewModel> ViewModel = WeakViewModel.Pin();
	if (!ViewModel)
	{
		return SNullWidget::NullWidget;
	}

	TViewModelPtr<ITrackExtension> TrackModel = ViewModel->FindAncestorOfType<ITrackExtension>(true);
	if (!TrackModel)
	{
		return SNullWidget::NullWidget;
	}

	UMovieSceneSubAssemblyTrack* Track = Cast<UMovieSceneSubAssemblyTrack>(TrackModel->GetTrack());
	if (!Track)
	{
		return SNullWidget::NullWidget;
	}

	constexpr bool bShouldCloseAfterMenuSelection = true;
	FMenuBuilder MenuBuilder(bShouldCloseAfterMenuSelection, nullptr);

	MenuBuilder.AddSubMenu(
		LOCTEXT("AddNewSequence", "Add New Sequence"),
		LOCTEXT("AddNewSequenceTooltip", "Add a new Sequence to this track using an existing Schema or Sequence as a base"),
		FNewMenuDelegate::CreateRaw(this, &FSubAssemblyTrackEditor::AddNewSequenceSubMenu, Track));

	MenuBuilder.AddSubMenu(
		LOCTEXT("AddReference", "Add Reference to Sequence"),
		LOCTEXT("AddReferenceTooltip", "Add a reference to an existing Sequence to this track"),
		FNewMenuDelegate::CreateRaw(this, &FSubAssemblyTrackEditor::AddReferenceSubMenu, Track));

	FSequencerUtilities::MakeTimeWarpMenuEntry(MenuBuilder, WeakViewModel);

	return MenuBuilder.MakeWidget();
}

void FSubAssemblyTrackEditor::AddNewSequenceSubMenu(FMenuBuilder& MenuBuilder, UMovieSceneSubAssemblyTrack* Track)
{
	MenuBuilder.AddSubMenu(
		LOCTEXT("UseSchemaTemplate", "Using Schema Template"),
		LOCTEXT("UseSchemaTemplateTooltip", "Use an existing Schema as the base for a new Subsequence"),
		FNewMenuDelegate::CreateLambda([this, Track](FMenuBuilder& InMenuBuilder)
			{
				InMenuBuilder.BeginSection(TEXT("SchemaTemplateSection"), LOCTEXT("AddNewSequenceFromSchema", "Add New Sequence Using Schema Template"));
				{
					// Only display CineAssemblySchemas in the asset picker
					TArray<FTopLevelAssetPath> ClassPaths = { UCineAssemblySchema::StaticClass()->GetClassPathName() };

					constexpr bool bUseAssetAsTemplate = true;
					TSharedRef<SWidget> AssetPickerWidget = BuildAssetPicker(Track, ClassPaths, bUseAssetAsTemplate);

					InMenuBuilder.AddWidget(AssetPickerWidget, FText::GetEmpty());
				}
				InMenuBuilder.EndSection();
			}));

	MenuBuilder.AddSubMenu(
		LOCTEXT("UseSequenceTemplate", "Using Sequence Template"),
		LOCTEXT("UseSequenceTemplateTooltip", "Use an existing Sequence/Assembly as the base for a new Subsequence"),
		FNewMenuDelegate::CreateLambda([this, Track](FMenuBuilder& InMenuBuilder)
			{
				InMenuBuilder.BeginSection(TEXT("SequenceTemplateSection"), LOCTEXT("AddNewSequenceFromSequence", "Add New Sequence Using Sequence Template"));
				{
					// Only display LevelSequences and CineAssemblies in the asset picker
					TArray<FTopLevelAssetPath> ClassPaths = { UCineAssembly::StaticClass()->GetClassPathName(), ULevelSequence::StaticClass()->GetClassPathName() };

					constexpr bool bUseAssetAsTemplate = true;
					TSharedRef<SWidget> AssetPickerWidget = BuildAssetPicker(Track, ClassPaths, bUseAssetAsTemplate);

					InMenuBuilder.AddWidget(AssetPickerWidget, FText::GetEmpty());
				}
				InMenuBuilder.EndSection();
			}));

	MenuBuilder.AddMenuEntry(
		LOCTEXT("EmptySequence", "Empty Sequence"),
		LOCTEXT("EmptySequenceTooltip", "Add a new blank Sequence to this track"),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateRaw(this, &FSubAssemblyTrackEditor::AddEmptySequence, Track))
	);
}

void FSubAssemblyTrackEditor::AddReferenceSubMenu(FMenuBuilder& MenuBuilder, UMovieSceneSubAssemblyTrack* Track)
{
	MenuBuilder.BeginSection(TEXT("SequenceReference"), LOCTEXT("AddReferenceToSequence", "Add Reference To Sequence"));
	{
		// Only display LevelSequences and CineAssemblies in the asset picker
		TArray<FTopLevelAssetPath> ClassPaths = { ULevelSequence::StaticClass()->GetClassPathName() , UCineAssembly::StaticClass()->GetClassPathName() };

		constexpr bool bUseAssetAsTemplate = false;
		TSharedRef<SWidget> AssetPickerWidget = BuildAssetPicker(Track, ClassPaths, bUseAssetAsTemplate);

		MenuBuilder.AddWidget(AssetPickerWidget, FText::GetEmpty());
	}
	MenuBuilder.EndSection();
}

TSharedRef<SWidget> FSubAssemblyTrackEditor::BuildAssetPicker(UMovieSceneSubAssemblyTrack* Track, TArray<FTopLevelAssetPath> ClassPaths, bool bUseAssetAsTemplate)
{
	FAssetPickerConfig AssetPickerConfig;
	AssetPickerConfig.bAllowNullSelection = false;
	AssetPickerConfig.bAddFilterUI = true;
	AssetPickerConfig.bShowTypeInColumnView = false;
	AssetPickerConfig.InitialAssetViewType = EAssetViewType::List;
	AssetPickerConfig.Filter.bRecursiveClasses = true;
	AssetPickerConfig.Filter.ClassPaths = ClassPaths;
	AssetPickerConfig.SaveSettingsName = TEXT("SubAssemblyTrackAssetPicker");

	if (bUseAssetAsTemplate)
	{
		AssetPickerConfig.OnAssetSelected = FOnAssetSelected::CreateRaw(this, &FSubAssemblyTrackEditor::OnAssetSelectedAsTemplate, Track);
		AssetPickerConfig.OnAssetEnterPressed = FOnAssetEnterPressed::CreateRaw(this, &FSubAssemblyTrackEditor::OnAssetEnterPressedAsTemplate, Track);
	}
	else
	{
		AssetPickerConfig.OnAssetSelected = FOnAssetSelected::CreateRaw(this, &FSubAssemblyTrackEditor::OnAssetSelectedAsReference, Track);
		AssetPickerConfig.OnAssetEnterPressed = FOnAssetEnterPressed::CreateRaw(this, &FSubAssemblyTrackEditor::OnAssetEnterPressedAsReference, Track);
	}

	TSharedPtr<ISequencer> SequencerPtr = GetSequencer();
	const float WidthOverride = SequencerPtr.IsValid() ? SequencerPtr->GetSequencerSettings()->GetAssetBrowserWidth() : 500.f;
	const float HeightOverride = SequencerPtr.IsValid() ? SequencerPtr->GetSequencerSettings()->GetAssetBrowserHeight() : 400.f;

	FContentBrowserModule& ContentBrowserModule = FModuleManager::Get().LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));

	return SNew(SBox)
		.WidthOverride(WidthOverride)
		.HeightOverride(HeightOverride)
		[
			ContentBrowserModule.Get().CreateAssetPicker(AssetPickerConfig)
		];
}

void FSubAssemblyTrackEditor::AddEmptySequence(UMovieSceneSubAssemblyTrack* Track)
{
	UCineAssembly* NewAssembly = CreateCineAssemblyFromTemplate(nullptr);
	FSubTrackEditor::AddSequenceToTrack(NewAssembly, Track);
}

void FSubAssemblyTrackEditor::OnAssetSelectedAsTemplate(const FAssetData& AssetData, UMovieSceneSubAssemblyTrack* Track)
{
	UCineAssembly* NewAssembly = CreateCineAssemblyFromTemplate(AssetData.GetAsset());
	FSubTrackEditor::AddSequenceToTrack(NewAssembly, Track);
}

void FSubAssemblyTrackEditor::OnAssetEnterPressedAsTemplate(const TArray<FAssetData>& AssetData, UMovieSceneSubAssemblyTrack* Track)
{
	if (AssetData.Num() > 0)
	{
		OnAssetSelectedAsTemplate(AssetData[0], Track);
	}
}

void FSubAssemblyTrackEditor::OnAssetSelectedAsReference(const FAssetData& AssetData, UMovieSceneSubAssemblyTrack* Track)
{
	if (UMovieSceneSequence* SelectedSequence = Cast<UMovieSceneSequence>(AssetData.GetAsset()))
	{
		FSubTrackEditor::AddSequenceToTrack(SelectedSequence, Track);
	}
}

void FSubAssemblyTrackEditor::OnAssetEnterPressedAsReference(const TArray<FAssetData>& AssetData, UMovieSceneSubAssemblyTrack* Track)
{
	if (AssetData.Num() > 0)
	{
		OnAssetSelectedAsReference(AssetData[0], Track);
	}
}

UCineAssembly* FSubAssemblyTrackEditor::CreateCineAssemblyFromTemplate(UObject* TemplateObject)
{
	// Get the Schema Template Sequence being edited by the Schema Sequencer, as well as a pointer to the Schema itself
	UMovieSceneSequence* SchemaTemplateSequence = GetSequencer()->GetFocusedMovieSceneSequence();
	UCineAssemblySchema* Schema = SchemaTemplateSequence->GetTypedOuter<UCineAssemblySchema>();

	// Create a new Assembly, owned by the Schema, and parented to the Schema Template Sequence
	UCineAssembly* NewAssembly = NewObject<UCineAssembly>(Schema, NAME_None);
	NewAssembly->SetParentAssembly(Schema->TemplateSequence);

	if (UCineAssemblySchema* SchemaTemplate = Cast<UCineAssemblySchema>(TemplateObject))
	{
		NewAssembly->Initialize();
		NewAssembly->SetSchema(SchemaTemplate);
		NewAssembly->AssemblyName.Resolved = FText::FromString(SchemaTemplate->SchemaName);
	}
	else if (UCineAssembly* AssemblyTemplate = Cast<UCineAssembly>(TemplateObject))
	{
		NewAssembly->InitializeFromTemplate(AssemblyTemplate);
		NewAssembly->AssemblyName = AssemblyTemplate->AssemblyName;
	}
	else if (ULevelSequence* SequenceTemplate = Cast<ULevelSequence>(TemplateObject))
	{
		NewAssembly->InitializeFromTemplate(SequenceTemplate);
		NewAssembly->AssemblyName.Template = SequenceTemplate->GetDisplayName().ToString();
		NewAssembly->AssemblyName.Resolved = FText::GetEmpty();
	}
	else
	{
		NewAssembly->Initialize();
		NewAssembly->AssemblyName.Template = TEXT("NewAssembly");
		NewAssembly->AssemblyName.Resolved = FText::GetEmpty();
	}

	if (UMovieScene* MovieScene = NewAssembly->GetMovieScene())
	{
		const UMovieSceneToolsProjectSettings* MovieSceneToolsProjectSettings = GetDefault<UMovieSceneToolsProjectSettings>();

		const FFrameRate TickResolution = MovieScene->GetTickResolution();
		const FFrameNumber DefaultStartFrame = (MovieSceneToolsProjectSettings->DefaultStartTime * TickResolution).FloorToFrame();
		const int32 DefaultDuration = (MovieSceneToolsProjectSettings->DefaultDuration * TickResolution).FloorToFrame().Value;
		MovieScene->SetPlaybackRange(DefaultStartFrame, DefaultDuration);
	}

	return NewAssembly;
}

#undef LOCTEXT_NAMESPACE
