// Copyright Epic Games, Inc. All Rights Reserved.

#include "MovieSceneAnimationMixerTrackEditor.h"

#include "Animation/AnimSequenceBase.h"
#include "UObject/UObjectIterator.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "ClassIconFinder.h"
#include "Components/SkeletalMeshComponent.h"
#include "Features/IModularFeatures.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "GameFramework/Actor.h"
#include "IMovieSceneAnimMixerItemMenuProvider.h"
#include "IMovieSceneAnimMixerTargetMenuProvider.h"
#include "AnimatedRange.h"
#include "IMovieSceneModule.h"
#include "ISequencer.h"
#include "MovieSceneAnimationMixerItemInterface.h"
#include "MovieSceneAnimationMixerLayer.h"
#include "MovieSceneAnimationMixerTrack.h"
#include "MovieSceneTrack.h"
#include "MVVM/Extensions/IObjectBindingExtension.h"
#include "MVVM/Extensions/ITrackExtension.h"
#include "MVVM/Extensions/ITrackRowExtension.h"
#include "MVVM/ViewModels/OutlinerColumns/OutlinerColumnTypes.h"
#include "MVVM/ViewModels/SequencerEditorViewModel.h"
#include "MVVM/ViewModels/TrackModel.h"
#include "MVVM/Views/SOutlinerItemViewBase.h"
#include "MVVM/Views/ViewUtilities.h"
#include "ScopedTransaction.h"
#include "Sections/MovieSceneSkeletalAnimationSection.h"
#include "MovieSceneAnimTransitionSectionBase.h"
#include "MVVM/ViewModels/SectionOutlinerModel.h"
#include "SequencerCommonHelpers.h"
#include "SequencerSectionPainter.h"
#include "SequencerUtilities.h"
#include "TimeToPixel.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Images/SImage.h"
#include "MVVM/AnimationMixerTrackModel.h"

#define LOCTEXT_NAMESPACE "MovieSceneAnimationMixerTrackEditor"


namespace UE::Sequencer
{

/**
 * Combo widget for selecting the animation mixer target type in the outliner.
 * Displays the current target icon and short name, and provides a dropdown menu
 * to change the target using registered IMovieSceneAnimMixerTargetMenuProvider instances.
 */
class SAnimMixerTargetComboWidget : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SAnimMixerTargetComboWidget) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, TWeakObjectPtr<UMovieSceneAnimationMixerTrack> InWeakTrack, TWeakPtr<ISequencer> InWeakSequencer, FGuid InObjectBinding)
	{
		WeakTrack = InWeakTrack;
		WeakSequencer = InWeakSequencer;
		ObjectBinding = InObjectBinding;

		ChildSlot
		.HAlign(HAlign_Left)
		[
			SNew(SBox)
			.WidthOverride(120.f)
			.Clipping(EWidgetClipping::ClipToBounds)
			[
				SNew(SComboButton)
				.ToolTipText(this, &SAnimMixerTargetComboWidget::GetTargetDisplayName)
				.OnGetMenuContent(this, &SAnimMixerTargetComboWidget::GetMenuContent)
				.ButtonContent()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(0.f, 0.f, 4.f, 0.f)
					[
						SNew(SImage)
						.Image(this, &SAnimMixerTargetComboWidget::GetTargetIcon)
						.Visibility(this, &SAnimMixerTargetComboWidget::GetTargetIconVisibility)
					]
					+ SHorizontalBox::Slot()
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(this, &SAnimMixerTargetComboWidget::GetTargetDisplayName)
						.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
					]
				]
			]
		];
	}

private:
	TSharedRef<SWidget> GetMenuContent()
	{
		FMenuBuilder MenuBuilder(true, nullptr);

		// Get the bound object for target menu providers
		UObject* BoundObject = nullptr;
		TSharedPtr<ISequencer> Sequencer = WeakSequencer.Pin();
		if (Sequencer && ObjectBinding.IsValid())
		{
			TArrayView<TWeakObjectPtr<>> BoundObjects = Sequencer->FindBoundObjects(ObjectBinding, Sequencer->GetFocusedTemplateID());
			if (BoundObjects.Num() > 0)
			{
				BoundObject = BoundObjects[0].Get();
			}
		}

		// Find all registered target menu providers
		TArray<IMovieSceneAnimMixerTargetMenuProvider*> Providers = IModularFeatures::Get().GetModularFeatureImplementations<IMovieSceneAnimMixerTargetMenuProvider>(IMovieSceneAnimMixerTargetMenuProvider::GetModularFeatureName());

		// Sort providers by priority (lower values appear first)
		Providers.Sort([](const IMovieSceneAnimMixerTargetMenuProvider& A, const IMovieSceneAnimMixerTargetMenuProvider& B)
		{
			return A.GetTargetMenuPriority() < B.GetTargetMenuPriority();
		});

		// Callback when a target is selected
		auto OnTargetSelected = [this](TInstancedStruct<FMovieSceneMixedAnimationTarget> Target)
		{
			SetTarget(MoveTemp(Target));
		};

		// Populate menu from all providers
		for (IMovieSceneAnimMixerTargetMenuProvider* Provider : Providers)
		{
			if (Provider)
			{
				Provider->PopulateTargetMenu(MenuBuilder, BoundObject, OnTargetSelected);
			}
		}

		return MenuBuilder.MakeWidget();
	}

	const FSlateBrush* GetTargetIcon() const
	{
		UMovieSceneAnimationMixerTrack* Track = WeakTrack.Get();
		if (Track)
		{
			const FMovieSceneMixedAnimationTarget* Target = Track->MixedAnimationTarget.GetPtr<FMovieSceneMixedAnimationTarget>();
			if (Target)
			{
				return Target->GetIcon();
			}
		}
		return nullptr;
	}

	EVisibility GetTargetIconVisibility() const
	{
		return GetTargetIcon() != nullptr ? EVisibility::Visible : EVisibility::Collapsed;
	}

	FText GetTargetDisplayName() const
	{
		UMovieSceneAnimationMixerTrack* Track = WeakTrack.Get();
		if (Track)
		{
			const FMovieSceneMixedAnimationTarget* Target = Track->MixedAnimationTarget.GetPtr<FMovieSceneMixedAnimationTarget>();
			if (Target)
			{
				return Target->GetShortDisplayName();
			}
		}
		return LOCTEXT("UnknownTarget", "Unknown");
	}

	void SetTarget(TInstancedStruct<FMovieSceneMixedAnimationTarget> NewTarget)
	{
		UMovieSceneAnimationMixerTrack* Track = WeakTrack.Get();
		TSharedPtr<ISequencer> Sequencer = WeakSequencer.Pin();
		if (Track && Sequencer)
		{
			FScopedTransaction Transaction(LOCTEXT("SetAnimMixerTarget", "Set Animation Mixer Target"));
			Track->Modify();
			Track->MixedAnimationTarget = MoveTemp(NewTarget);
			Sequencer->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::TrackValueChanged);
		}
	}

	TWeakObjectPtr<UMovieSceneAnimationMixerTrack> WeakTrack;
	TWeakPtr<ISequencer> WeakSequencer;
	FGuid ObjectBinding;
};

class FAnimMixerAnimationSection
	: public FCommonAnimationSection
{
public:

	FAnimMixerAnimationSection(UMovieSceneSection& InSection, TWeakPtr<ISequencer> InSequencer)
		: FCommonAnimationSection(InSection, InSequencer)
	{}

	virtual int32 OnPaintSection(FSequencerSectionPainter& Painter) const override
	{
		// Check if we're in section outliner mode (layer expanded, each section on its own row)
		// In outliner mode, sections don't visually overlap so no transition padding is needed
		const bool bIsInOutlinerMode = Painter.SectionModel &&
			Painter.SectionModel->FindAncestorOfType<UE::Sequencer::FSectionOutlinerModel>().IsValid();

		// Calculate transition padding using the accurate time converter before painting
		// This value will be used by GetContentPadding() which is called after OnPaintSection()
		CachedTransitionPaddingLeft = bIsInOutlinerMode ? 0.0f : CalculateTransitionPadding(Painter.GetTimeConverter());

		return FCommonAnimationSection::OnPaintSection(Painter);
	}

	virtual FMargin GetContentPadding() const override
	{
		FMargin BasePadding = FCommonAnimationSection::GetContentPadding();

		// Add the transition padding that was calculated in OnPaintSection
		BasePadding.Left += CachedTransitionPaddingLeft;

		return BasePadding;
	}

private:

	float CalculateTransitionPadding(const FTimeToPixel& TimeConverter) const
	{
		// Check if there's a transition section overlapping the start of this section
		// If so, calculate extra left padding so the text appears after the transition
		UMovieSceneSection* Section = WeakSection.Get();
		if (!Section || !Section->HasStartFrame())
		{
			return 0.0f;
		}

		UMovieSceneAnimationMixerTrack* MixerTrack = Cast<UMovieSceneAnimationMixerTrack>(Section->GetTypedOuter<UMovieSceneTrack>());
		if (!MixerTrack)
		{
			return 0.0f;
		}

		// Find any transition that references this section as the "to" section
		TArray<UMovieSceneAnimTransitionSectionBase*> Transitions = MixerTrack->FindTransitionsForSection(Section);
		for (UMovieSceneAnimTransitionSectionBase* Transition : Transitions)
		{
			if (Transition && Transition->ToSection == Section)
			{
				// This is the "to" section of a transition - calculate padding for the transition width
				TRange<FFrameNumber> TransitionRange = Transition->GetRange();
				if (!TransitionRange.IsEmpty() && TransitionRange.HasLowerBound() && TransitionRange.HasUpperBound())
				{
					// Use the accurate time converter to calculate pixel width
					FFrameNumber TransitionStart = TransitionRange.GetLowerBoundValue();
					FFrameNumber TransitionEnd = TransitionRange.GetUpperBoundValue();

					float StartPixel = TimeConverter.FrameToPixel(TransitionStart);
					float EndPixel = TimeConverter.FrameToPixel(TransitionEnd);
					float TransitionPixels = EndPixel - StartPixel;

					// Add padding with a small margin
					return TransitionPixels + 4.0f;
				}
				break;  // Only need to handle one transition at the start
			}
		}

		return 0.0f;
	}

	// Cached transition padding calculated in OnPaintSection for use in GetContentPadding
	mutable float CachedTransitionPaddingLeft = 0.0f;

public:

	virtual void BuildSectionContextMenu(FMenuBuilder& MenuBuilder, const FGuid& ObjectBinding) override
	{
		FCommonAnimationSection::BuildSectionContextMenu(MenuBuilder, ObjectBinding);

		UMovieSceneSkeletalAnimationSection* AnimSection = Cast<UMovieSceneSkeletalAnimationSection>(WeakSection.Get());
		if (AnimSection)
		{
			MenuBuilder.AddSubMenu(
				LOCTEXT("RootTransform_Label", "Root Transform"),
				LOCTEXT("RootTransform_Tooltip", "Options for root transform behavior from this anim clip"),
				FNewMenuDelegate::CreateSP(this, &FAnimMixerAnimationSection::PopulateRootTransformMenu)
			);
		}

		// Add "Create Transition To..." submenu for overlapping sections
		UMovieSceneSection* Section = WeakSection.Get();
		if (Section)
		{
			UMovieSceneAnimationMixerTrack* MixerTrack = Cast<UMovieSceneAnimationMixerTrack>(Section->GetTypedOuter<UMovieSceneTrack>());
			if (MixerTrack)
			{
				TArray<UMovieSceneSection*> OverlappingSections = MixerTrack->FindOverlappingSections(Section);
				if (OverlappingSections.Num() > 0)
				{
					MenuBuilder.AddSubMenu(
						LOCTEXT("CreateTransition_Label", "Create Transition To..."),
						LOCTEXT("CreateTransition_Tooltip", "Create a transition between this section and an overlapping section"),
						FNewMenuDelegate::CreateSP(this, &FAnimMixerAnimationSection::PopulateCreateTransitionMenu)
					);
				}
			}
		}
	}

	UMovieSceneRootMotionSettingsDecoration* FindRootDecoration() const
	{
		UMovieSceneSkeletalAnimationSection* AnimSection = Cast<UMovieSceneSkeletalAnimationSection>(WeakSection.Get());
		return AnimSection ? AnimSection->FindDecoration<UMovieSceneRootMotionSettingsDecoration>() : nullptr;
	}

	UMovieSceneRootMotionSettingsDecoration* FindOrCreateRootDecoration() const
	{
		UMovieSceneSkeletalAnimationSection* AnimSection = Cast<UMovieSceneSkeletalAnimationSection>(WeakSection.Get());
		if (AnimSection)
		{
			UMovieSceneRootMotionSettingsDecoration* Decoration = AnimSection->FindDecoration<UMovieSceneRootMotionSettingsDecoration>();
			if (!Decoration)
			{
				AnimSection->Modify();
				Decoration = AnimSection->GetOrCreateDecoration<UMovieSceneRootMotionSettingsDecoration>();
			}
			return Decoration;
		}
		return nullptr;
	}

	void PopulateRootTransformMenu(FMenuBuilder& MenuBuilder)
	{
		MenuBuilder.BeginSection(NAME_None, LOCTEXT("RootTransformModeSection_Label", "Root Transform Mode"));
		{
			FCanExecuteAction AlwaysExecute = FCanExecuteAction::CreateLambda([] { return true; });

			MenuBuilder.AddMenuEntry(
				LOCTEXT("RootTransformMode_None", "From Animation"),
				LOCTEXT("RootTransformMode_None_Tip", "Use the root motion transform directly from the animation asset"),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateSP(this, &FAnimMixerAnimationSection::SetRootTransformNone),
					AlwaysExecute,
					FIsActionChecked::CreateSP(this, &FAnimMixerAnimationSection::IsTransformMode, EMovieSceneRootMotionTransformMode::Asset)
				),
				NAME_None,
				EUserInterfaceActionType::RadioButton
			);

			MenuBuilder.AddMenuEntry(
				LOCTEXT("RootTransformMode_Offset", "Offset From Animation"),
				LOCTEXT("RootTransformMode_Offset_Toolitp", "Offset the root motion transform using keyframed values"),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateSP(this, &FAnimMixerAnimationSection::SetRootTransformOffset),
					AlwaysExecute,
					FIsActionChecked::CreateSP(this, &FAnimMixerAnimationSection::IsTransformMode, EMovieSceneRootMotionTransformMode::Offset)
				),
				NAME_None,
				EUserInterfaceActionType::RadioButton
			);

			MenuBuilder.AddMenuEntry(
				LOCTEXT("RootTransformMode_Override", "Manual Override"),
				LOCTEXT("RootTransformMode_Override_Toolitp", "Completely override the root motion transform using keyframed values"),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateSP(this, &FAnimMixerAnimationSection::SetRootTransformOverride),
					AlwaysExecute,
					FIsActionChecked::CreateSP(this, &FAnimMixerAnimationSection::IsTransformMode, EMovieSceneRootMotionTransformMode::Override)
				),
				NAME_None,
				EUserInterfaceActionType::RadioButton
			);
		}
		MenuBuilder.EndSection();

		UMovieSceneRootMotionSettingsDecoration* Decoration = FindRootDecoration();
		if (Decoration && Decoration->GetRootTransformMode() == EMovieSceneRootMotionTransformMode::Offset)
		{
			MenuBuilder.BeginSection(NAME_None, LOCTEXT("RootTransformOffset_Label", "Offset"));
			{
				MenuBuilder.AddMenuEntry(
					LOCTEXT("RecenterRootTransform", "Re-center Root Transform"),
					LOCTEXT("RecenterRootTransform_Tooltip", "Center the root transform for this animation around its current position"),
					FSlateIcon(),
					FUIAction(
						FExecuteAction::CreateSP(this, &FAnimMixerAnimationSection::RecenterRootTransform)
					)
				);
			}
		}
	}

	bool IsTransformMode(EMovieSceneRootMotionTransformMode Mode) const
	{
		if (UMovieSceneRootMotionSettingsDecoration* Decoration = FindRootDecoration())
		{
			return Decoration->GetRootTransformMode() == Mode;
		}
		return Mode == EMovieSceneRootMotionTransformMode::Asset;
	}

	void SetRootTransformNone()
	{
		FScopedTransaction Transaction(LOCTEXT("SetRootTransformNone", "Use Root Transform from Asset"));

		UMovieSceneSkeletalAnimationSection*         AnimSection = Cast<UMovieSceneSkeletalAnimationSection>(WeakSection.Get());
		UMovieSceneRootMotionSettingsDecoration* Decoration  = FindOrCreateRootDecoration();
		if (Decoration && AnimSection)
		{
			Decoration->Modify();
			Decoration->TransformMode.SetDefault((uint8)EMovieSceneRootMotionTransformMode::Asset);
			AnimSection->InvalidateChannelProxy();
		}
	}
	void SetRootTransformOffset()
	{
		FScopedTransaction Transaction(LOCTEXT("SetRootTransformOffset", "Offset Root Transform from Asset"));

		UMovieSceneSkeletalAnimationSection*         AnimSection = Cast<UMovieSceneSkeletalAnimationSection>(WeakSection.Get());
		UMovieSceneRootMotionSettingsDecoration* Decoration  = FindOrCreateRootDecoration();
		if (Decoration && AnimSection)
		{
			Decoration->Modify();
			Decoration->TransformMode.SetDefault((uint8)EMovieSceneRootMotionTransformMode::Offset);
			AnimSection->InvalidateChannelProxy();
		}
	}
	void SetRootTransformOverride()
	{
		FScopedTransaction Transaction(LOCTEXT("SetRootTransformOverride", "Override Root Transform"));

		UMovieSceneSkeletalAnimationSection*         AnimSection = Cast<UMovieSceneSkeletalAnimationSection>(WeakSection.Get());
		UMovieSceneRootMotionSettingsDecoration* Decoration  = FindOrCreateRootDecoration();
		if (Decoration && AnimSection)
		{
			Decoration->Modify();
			Decoration->TransformMode.SetDefault((uint8)EMovieSceneRootMotionTransformMode::Override);
			AnimSection->InvalidateChannelProxy();
		}
	}
	void RecenterRootTransform()
	{
		FScopedTransaction Transaction(LOCTEXT("RecenterRootTransform", "Re-center Root Transform"));

		TSharedPtr<ISequencer> SequencerPtr = Sequencer.Pin();

		UMovieSceneSkeletalAnimationSection*         AnimSection = Cast<UMovieSceneSkeletalAnimationSection>(WeakSection.Get());
		UMovieSceneRootMotionSettingsDecoration* Decoration  = FindRootDecoration();
		UAnimSequenceBase*                           Animation   = AnimSection ? AnimSection->GetAnimation() : nullptr;

		if (SequencerPtr && Decoration && Animation)
		{
			Decoration->Modify();

			FQualifiedFrameTime Time = SequencerPtr->GetLocalTime();
			double AnimTime = AnimSection->MapTimeToAnimation(Time.Time, Time.Rate);

			FAnimExtractContext CurrentExtractContext(AnimTime);
			FTransform CurrentTransform  = Animation->ExtractRootTrackTransform(CurrentExtractContext, nullptr);

			Decoration->RootOriginLocation = CurrentTransform.GetTranslation();
		}
	}

	void PopulateCreateTransitionMenu(FMenuBuilder& MenuBuilder)
	{
		UMovieSceneSection* Section = WeakSection.Get();
		if (!Section)
		{
			return;
		}

		UMovieSceneAnimationMixerTrack* MixerTrack = Cast<UMovieSceneAnimationMixerTrack>(Section->GetTypedOuter<UMovieSceneTrack>());
		if (!MixerTrack)
		{
			return;
		}

		TArray<UMovieSceneSection*> OverlappingSections = MixerTrack->FindOverlappingSections(Section);

		// Get all non-abstract transition section classes
		TArray<UClass*> TransitionClasses;
		for (TObjectIterator<UClass> It; It; ++It)
		{
			UClass* Class = *It;
			if (Class->IsChildOf(UMovieSceneAnimTransitionSectionBase::StaticClass()) &&
				!Class->HasAnyClassFlags(CLASS_Abstract) &&
				Class != UMovieSceneAnimTransitionSectionBase::StaticClass())
			{
				TransitionClasses.Add(Class);
			}
		}

		// Sort by display name
		TransitionClasses.Sort([](const UClass& A, const UClass& B)
		{
			return A.GetDisplayNameText().CompareTo(B.GetDisplayNameText()) < 0;
		});

		for (UMovieSceneSection* OtherSection : OverlappingSections)
		{
			// Skip sections without start frames (unbounded sections can't have meaningful transitions)
			if (!Section->HasStartFrame() || !OtherSection->HasStartFrame())
			{
				continue;
			}

			// Determine from/to based on start time
			UMovieSceneSection* FromSection = Section;
			UMovieSceneSection* ToSection = OtherSection;
			if (OtherSection->GetInclusiveStartFrame() < Section->GetInclusiveStartFrame())
			{
				FromSection = OtherSection;
				ToSection = Section;
			}

			// Check if a transition already exists for this pair
			UMovieSceneAnimTransitionSectionBase* ExistingTransition = MixerTrack->FindTransitionForPair(FromSection, ToSection);
			if (ExistingTransition)
			{
				continue; // Skip - transition already exists
			}

			// Get a display name for the other section
			FText OtherSectionName = FText::FromString(OtherSection->GetName());
			if (UMovieSceneSkeletalAnimationSection* OtherAnimSection = Cast<UMovieSceneSkeletalAnimationSection>(OtherSection))
			{
				if (UAnimSequenceBase* Animation = OtherAnimSection->GetAnimation())
				{
					OtherSectionName = FText::FromString(Animation->GetName());
				}
			}

			// Add submenu for this overlapping section with transition type options
			MenuBuilder.AddSubMenu(
				OtherSectionName,
				FText::Format(LOCTEXT("CreateTransitionTo_Tooltip", "Create a transition to {0}"), OtherSectionName),
				FNewMenuDelegate::CreateSP(this, &FAnimMixerAnimationSection::PopulateTransitionTypeMenu, OtherSection, TransitionClasses)
			);
		}
	}

	void PopulateTransitionTypeMenu(FMenuBuilder& MenuBuilder, UMovieSceneSection* OtherSection, TArray<UClass*> TransitionClasses)
	{
		UMovieSceneSection* Section = WeakSection.Get();
		if (!Section || !OtherSection)
		{
			return;
		}

		// Skip sections without start frames
		if (!Section->HasStartFrame() || !OtherSection->HasStartFrame())
		{
			return;
		}

		// Determine from/to based on start time
		UMovieSceneSection* FromSection = Section;
		UMovieSceneSection* ToSection = OtherSection;
		if (OtherSection->GetInclusiveStartFrame() < Section->GetInclusiveStartFrame())
		{
			FromSection = OtherSection;
			ToSection = Section;
		}

		for (UClass* TransitionClass : TransitionClasses)
		{
			FText DisplayName = TransitionClass->GetDisplayNameText();

			MenuBuilder.AddMenuEntry(
				DisplayName,
				FText::Format(LOCTEXT("CreateTransitionOfType_Tooltip", "Create a {0} transition"), DisplayName),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateSP(this, &FAnimMixerAnimationSection::CreateTransitionToSection, FromSection, ToSection, TransitionClass)
				)
			);
		}
	}

	void CreateTransitionToSection(UMovieSceneSection* FromSection, UMovieSceneSection* ToSection, UClass* TransitionClass)
	{
		if (!FromSection || !ToSection || !TransitionClass)
		{
			return;
		}

		UMovieSceneAnimationMixerTrack* MixerTrack = Cast<UMovieSceneAnimationMixerTrack>(FromSection->GetTypedOuter<UMovieSceneTrack>());
		if (!MixerTrack)
		{
			return;
		}

		FScopedTransaction Transaction(LOCTEXT("CreateTransition", "Create Transition"));

		MixerTrack->CreateTransitionSectionOfType(FromSection, ToSection, TransitionClass);
	}
};

TMap<const UClass*, FOnMakeSectionInterfaceDelegate> FAnimationMixerTrackEditor::MakeSectionInterfaceCallbacks;

TSharedRef<ISequencerTrackEditor> FAnimationMixerTrackEditor::CreateTrackEditor(TSharedRef<ISequencer> InSequencer)
{
	return MakeShareable(new FAnimationMixerTrackEditor(InSequencer));
}

FAnimationMixerTrackEditor::FAnimationMixerTrackEditor(TSharedRef<ISequencer> InSequencer)
	: FCommonAnimationTrackEditor(InSequencer)
{
}

void FAnimationMixerTrackEditor::OnInitialize()
{
	FCommonAnimationTrackEditor::OnInitialize();

	// Register as animation mixer item menu provider
	IModularFeatures::Get().RegisterModularFeature(IMovieSceneAnimMixerItemMenuProvider::GetModularFeatureName(), this);
}

void FAnimationMixerTrackEditor::OnRelease()
{
	// Unregister as animation mixer item menu provider
	IModularFeatures::Get().UnregisterModularFeature(IMovieSceneAnimMixerItemMenuProvider::GetModularFeatureName(), this);

	FCommonAnimationTrackEditor::OnRelease();
}

const UClass* FAnimationMixerTrackEditor::GetHandledMixerItemClass() const
{
	// Animation Mixer track editor doesn't handle any specific mixer item class
	// It only provides the "Animation Mixer" entry in the Object Binding Animation menu
	return nullptr;
}

FText FAnimationMixerTrackEditor::GetDisplayName() const
{
	return LOCTEXT("AnimationMixerTrackEditor_DisplayName", "Animation Mixer");
}

void FAnimationMixerTrackEditor::BuildObjectBindingTrackMenu(FMenuBuilder& MenuBuilder, const TArray<FGuid>& ObjectBindings, const UClass* ObjectClass)
{
	// Animation Mixer contributes to the Animation submenu via PopulateObjectBindingAnimationMenu instead.
	// The base class FCommonAnimationTrackEditor::BuildObjectBindingTrackMenu creates the Animation submenu,
	// so we override to empty here to avoid creating duplicate Animation submenus.
}

void FAnimationMixerTrackEditor::PopulateAddMixerItemMenu(FMenuBuilder& MenuBuilder, TArray<FGuid> ObjectBindings, UMovieSceneTrack* Track, TSharedPtr<ISequencer> Sequencer, int32 RowIndex)
{
	// Animation Mixer track editor doesn't contribute skeletal animations to the mixer '+' menu.
	// FSkeletalAnimationTrackEditor (which also inherits from FCommonAnimationTrackEditor) handles that.
}

void FAnimationMixerTrackEditor::PopulateObjectBindingAnimationMenu(FMenuBuilder& MenuBuilder, const TArray<FGuid>& ObjectBindings, const UClass* ObjectClass, bool bIsInsideSubmenu)
{
	if (ObjectClass != nullptr && (ObjectClass->IsChildOf(USkeletalMeshComponent::StaticClass()) || ObjectClass->IsChildOf(AActor::StaticClass())))
	{
		MenuBuilder.AddSubMenu(
			LOCTEXT("AddAnimationTrack", "Animation Mixer"),
			LOCTEXT("AddAnimationTrackTooltip", "Adds a new animation track for playing back Anim Sequences and other sources of animation."),
			FNewMenuDelegate::CreateSP(this, &FAnimationMixerTrackEditor::BuildTargetSelectionMenu, TArray<FGuid>(ObjectBindings), ObjectClass),
			FUIAction(),
			NAME_None,
			EUserInterfaceActionType::None,
			false,
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "Sequencer.Tracks.Animation")
		);
	}
}

void FAnimationMixerTrackEditor::BuildTargetSelectionMenu(FMenuBuilder& MenuBuilder, TArray<FGuid> ObjectBindings, const UClass* ObjectClass)
{
	// Get the bound object for target menu providers
	UObject* BoundObject = nullptr;
	TSharedPtr<ISequencer> Sequencer = GetSequencer();
	if (Sequencer && ObjectBindings.Num() > 0)
	{
		TArrayView<TWeakObjectPtr<>> BoundObjects = Sequencer->FindBoundObjects(ObjectBindings[0], Sequencer->GetFocusedTemplateID());
		if (BoundObjects.Num() > 0)
		{
			BoundObject = BoundObjects[0].Get();
		}
	}

	// Find all registered target menu providers
	TArray<IMovieSceneAnimMixerTargetMenuProvider*> Providers = IModularFeatures::Get().GetModularFeatureImplementations<IMovieSceneAnimMixerTargetMenuProvider>(IMovieSceneAnimMixerTargetMenuProvider::GetModularFeatureName());

	// Sort providers by priority (lower values appear first)
	Providers.Sort([](const IMovieSceneAnimMixerTargetMenuProvider& A, const IMovieSceneAnimMixerTargetMenuProvider& B)
	{
		return A.GetTargetMenuPriority() < B.GetTargetMenuPriority();
	});

	// Callback when a target is selected
	auto OnTargetSelected = [this, ObjectBindings](TInstancedStruct<FMovieSceneMixedAnimationTarget> Target)
	{
		HandleAddMixerTrackWithTarget(ObjectBindings, MoveTemp(Target));
	};

	// Populate menu from all providers
	for (IMovieSceneAnimMixerTargetMenuProvider* Provider : Providers)
	{
		if (Provider)
		{
			Provider->PopulateTargetMenu(MenuBuilder, BoundObject, OnTargetSelected);
		}
	}
}

void FAnimationMixerTrackEditor::HandleAddMixerTrackWithTarget(TArray<FGuid> ObjectBindings, TInstancedStruct<FMovieSceneMixedAnimationTarget> Target)
{
	UMovieScene* MovieScene = GetFocusedMovieScene();

	if (MovieScene == nullptr)
	{
		return;
	}

	if (MovieScene->IsReadOnly())
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("AddMixerTrack_Transaction", "Add Mixer Track"));

	MovieScene->Modify();

	for (const FGuid& Guid : ObjectBindings)
	{
		FFindOrCreateTrackResult TrackResult = FindOrCreateTrackForObject(Guid, UMovieSceneAnimationMixerTrack::StaticClass());
		if (TrackResult.bWasCreated)
		{
			UMovieSceneAnimationMixerTrack* MixerTrack = CastChecked<UMovieSceneAnimationMixerTrack>(TrackResult.Track);
			MixerTrack->SetDisplayName(MixerTrack->GetDefaultDisplayName());
			MixerTrack->MixedAnimationTarget = Target;
		}
	}
}

TSharedPtr<SWidget> FAnimationMixerTrackEditor::BuildOutlinerColumnWidget(const FBuildColumnWidgetParams& Params, const FName& ColumnName)
{
	using namespace UE::Sequencer;

	TViewModelPtr<FSequencerEditorViewModel> Editor       = Params.Editor->CastThisShared<FSequencerEditorViewModel>();
	TViewModelPtr<IOutlinerExtension>        OutlinerItem = Params.ViewModel.ImplicitCast();
	if (!Editor || !OutlinerItem)
	{
		return SNullWidget::NullWidget;
	}

	if (ColumnName == FCommonOutlinerNames::Add)
	{
		// Don't show '+' button on layers with child tracks
		if (TViewModelPtr<ITrackRowExtension> TrackRowExtension = Params.ViewModel.ImplicitCast())
		{
			UMovieSceneAnimationMixerTrack* MixerTrack = Cast<UMovieSceneAnimationMixerTrack>(TrackRowExtension->GetParentTrack());
			if (MixerTrack)
			{
				const int32 LayerRowIndex = TrackRowExtension->GetRowIndex();
				UMovieSceneAnimationMixerLayer* Layer = MixerTrack->GetLayer(LayerRowIndex);
				if (Layer && Layer->HasChildTrack())
				{
					// Layer has a child track - don't show '+' button
					return SNullWidget::NullWidget;
				}
			}
		}

		return MakeAddButton(
			LOCTEXT("AddSection", "Section"),
			FOnGetContent::CreateSP(
				this,
				&FAnimationMixerTrackEditor::BuildAddSectionSubMenu,
				TWeakViewModelPtr<IOutlinerExtension>(OutlinerItem),
				TWeakViewModelPtr<FSequencerEditorViewModel>(Editor)
			),
			Params.ViewModel);
	}

	if (ColumnName == FCommonOutlinerNames::Edit)
	{
		// Only show target combo on the track itself, not on layers
		if (TViewModelPtr<FAnimationMixerTrackModel> TrackModel = Params.ViewModel.ImplicitCast())
		{
			if (UMovieSceneAnimationMixerTrack* MixerTrack = Cast<UMovieSceneAnimationMixerTrack>(TrackModel->GetTrack()))
			{
				// Get the object binding for this track
				FGuid ObjectBindingGuid;
				if (TViewModelPtr<IObjectBindingExtension> ObjectBinding = Params.ViewModel->FindAncestorOfType<IObjectBindingExtension>())
				{
					ObjectBindingGuid = ObjectBinding->GetObjectGuid();
				}

				return SNew(SAnimMixerTargetComboWidget, MixerTrack, GetSequencer(), ObjectBindingGuid);
			}
		}
	}

	return FMovieSceneTrackEditor::BuildOutlinerColumnWidget(Params, ColumnName);
}

bool FAnimationMixerTrackEditor::SupportsSequence(UMovieSceneSequence* InSequence) const
{
	return true;
}

bool FAnimationMixerTrackEditor::SupportsType(TSubclassOf<UMovieSceneTrack> Type) const
{
	return (Type == UMovieSceneAnimationMixerTrack::StaticClass());
}

const FSlateBrush* FAnimationMixerTrackEditor::GetIconBrush() const
{
	return FAppStyle::GetBrush("Sequencer.Tracks.Animation");
}

TSubclassOf<UMovieSceneCommonAnimationTrack> FAnimationMixerTrackEditor::GetTrackClass() const
{
	return UMovieSceneAnimationMixerTrack::StaticClass();
}

TSharedRef<ISequencerSection> FAnimationMixerTrackEditor::MakeSectionInterface(UMovieSceneSection& SectionObject, UMovieSceneTrack& Track, FGuid ObjectBinding)
{
	check( SupportsType( SectionObject.GetOuter()->GetClass() ) );
	
	if (SectionObject.IsA<UMovieSceneSkeletalAnimationSection>())
	{
		return MakeShared<FAnimMixerAnimationSection>(SectionObject, GetSequencer());
	}

	if (FOnMakeSectionInterfaceDelegate* MakeSectionInterfaceDelegate = MakeSectionInterfaceCallbacks.Find(SectionObject.GetClass()))
	{
		if ((*MakeSectionInterfaceDelegate).IsBound())
		{
			return (*MakeSectionInterfaceDelegate).Execute(SectionObject, Track, ObjectBinding);
		}
	}

	return FMovieSceneTrackEditor::MakeSectionInterface(SectionObject, Track, ObjectBinding);
}

TSharedRef<SWidget> FAnimationMixerTrackEditor::BuildAddSectionSubMenu(TWeakViewModelPtr<IOutlinerExtension> WeakViewModel, TWeakViewModelPtr<FSequencerEditorViewModel> WeakEditor)
{
	TViewModelPtr<ITrackExtension> Track = WeakViewModel.ImplicitPin();
	TViewModelPtr<ITrackRowExtension> LayerExtension = WeakViewModel.ImplicitPin();
	UMovieSceneAnimationMixerTrack* MixerTrack = LayerExtension ? Cast<UMovieSceneAnimationMixerTrack>(LayerExtension->GetParentTrack())
													   : Track ? Cast<UMovieSceneAnimationMixerTrack>(Track->GetTrack()) : nullptr;
	if (!MixerTrack)
	{
		return SNullWidget::NullWidget;
	}


	// Lambda for creating sections with defaults
	auto CreateNewSection = [WeakViewModel, WeakEditor](FTopLevelAssetPath ClassPath)
	{
		UClass* SectionClass = FSoftClassPath(ClassPath.ToString()).TryLoadClass<UMovieSceneSection>();
		if (!SectionClass)
		{
			return;
		}

		check(SectionClass && SectionClass->IsChildOf(UMovieSceneSection::StaticClass()) && SectionClass->ImplementsInterface(UMovieSceneAnimationMixerItemInterface::StaticClass()));

		TViewModelPtr<ITrackExtension>           Track = WeakViewModel.ImplicitPin();
		TViewModelPtr<ITrackRowExtension> LayerExtension = WeakViewModel.ImplicitPin();
		TViewModelPtr<FSequencerEditorViewModel> Editor    = WeakEditor.Pin();
		TSharedPtr<ISequencer>                   Sequencer = Editor ? Editor->GetSequencer() : nullptr;

		UMovieSceneAnimationMixerTrack* MixerTrack = LayerExtension ? Cast<UMovieSceneAnimationMixerTrack>(LayerExtension->GetParentTrack())
														   : Track ? Cast<UMovieSceneAnimationMixerTrack>(Track->GetTrack()) : nullptr;
		if (Sequencer && MixerTrack)
		{
			FScopedTransaction Transaction(FText::Format(LOCTEXT("AddSectionTransaction", "Add New {0} Section"), SectionClass->GetDisplayNameText()));

			MixerTrack->Modify();

			UMovieSceneSection* NewSection = NewObject<UMovieSceneSection>(MixerTrack, SectionClass, NAME_None, RF_Transactional);

			// Determine row index based on whether we're adding to a layer model or the track model
			int32 NewRowIndex;
			if (LayerExtension)
			{
				// Adding to a specific layer - use the layer's row index
				NewRowIndex = LayerExtension->GetRowIndex();
			}
			else
			{
				// Adding to the track model - find next available row
				int32 MaxRowIndex = -1;
				for (UMovieSceneSection* Section : MixerTrack->GetAllSections())
				{
					MaxRowIndex = FMath::Max(MaxRowIndex, Section->GetRowIndex());
				}

				NewRowIndex = FMath::Max(MaxRowIndex + 1, MixerTrack->GetNextChildTrackRowIndex());
			}

			NewSection->SetRowIndex(NewRowIndex);

			MixerTrack->AddSection(*NewSection);

			Sequencer->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::MovieSceneStructureItemAdded);
		}
	};

	// Lambda for creating child tracks with defaults
	auto CreateNewChildTrack = [WeakViewModel, WeakEditor](FGuid ObjectBinding, FTopLevelAssetPath ClassPath)
	{
		UClass* TrackClass = FSoftClassPath(ClassPath.ToString()).TryLoadClass<UMovieSceneTrack>();
		if (!TrackClass)
		{
			return;
		}

		check(TrackClass && TrackClass->IsChildOf(UMovieSceneTrack::StaticClass()) && TrackClass->ImplementsInterface(UMovieSceneAnimationMixerItemInterface::StaticClass()));

		TViewModelPtr<ITrackExtension>           Track = WeakViewModel.ImplicitPin(); 
		TViewModelPtr<ITrackRowExtension> LayerExtension = WeakViewModel.ImplicitPin();

		TViewModelPtr<FSequencerEditorViewModel> Editor    = WeakEditor.Pin();
		TSharedPtr<ISequencer>                   Sequencer = Editor ? Editor->GetSequencer() : nullptr;

		UMovieSceneAnimationMixerTrack* MixerTrack = LayerExtension ? Cast<UMovieSceneAnimationMixerTrack>(LayerExtension->GetParentTrack())
														   : Track ? Cast<UMovieSceneAnimationMixerTrack>(Track->GetTrack()) : nullptr;
		if (Sequencer && MixerTrack)
		{
			// Cannot add child tracks to a non-empty layer
			if (LayerExtension)
			{
				const int32 LayerRowIndex = LayerExtension->GetRowIndex();
				UMovieSceneAnimationMixerLayer* Layer = MixerTrack->GetLayer(LayerRowIndex);
				if (Layer && !Layer->IsEmpty())
				{
					// Layer already has content - cannot add a child track
					return;
				}
			}

			FScopedTransaction Transaction(FText::Format(LOCTEXT("AddChildTrackTransaction", "Add New {0} Child Track"), TrackClass->GetDisplayNameText()));

			MixerTrack->Modify();

			// Determine row index based on whether we're adding to a layer model or the track model
			int32 NewRowIndex;
			if (LayerExtension)
			{
				// Adding to a specific layer - use the layer's row index
				NewRowIndex = LayerExtension->GetRowIndex();
			}
			else
			{
				// Adding to the track model - find next available row
				int32 MaxRowIndex = -1;
				for (UMovieSceneSection* Section : MixerTrack->GetAllSections())
				{
					MaxRowIndex = FMath::Max(MaxRowIndex, Section->GetRowIndex());
				}

				NewRowIndex = FMath::Max(MaxRowIndex + 1, MixerTrack->GetNextChildTrackRowIndex());
			}

			UMovieSceneTrack* NewChildTrack = MixerTrack->AddChildTrack(ObjectBinding, TrackClass, NewRowIndex);

			Sequencer->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::MovieSceneStructureItemAdded);
		}
	};

	FMenuBuilder MenuBuilder(true, nullptr);

	// Layer management
	// Only show on the track-level menu (not on individual layer menus)
	if (!LayerExtension.IsValid())
	{
		MenuBuilder.BeginSection(NAME_None, LOCTEXT("LayerManagement_Label", "Layer Management"));
		{
			MenuBuilder.AddMenuEntry(
				LOCTEXT("AddLayer", "Layer"),
				LOCTEXT("AddLayer_Tooltip", "Add an empty layer at the end of the track"),
				FSlateIcon(),
				FUIAction(FExecuteAction::CreateLambda([WeakViewModel, WeakEditor]()
				{
					TViewModelPtr<ITrackExtension>           Track     = WeakViewModel.ImplicitPin();
					TViewModelPtr<FSequencerEditorViewModel> Editor    = WeakEditor.Pin();
					TSharedPtr<ISequencer>                   Sequencer = Editor ? Editor->GetSequencer() : nullptr;

					UMovieSceneAnimationMixerTrack* MixerTrack = Track ? Cast<UMovieSceneAnimationMixerTrack>(Track->GetTrack()) : nullptr;
					if (Sequencer && MixerTrack)
					{
						FScopedTransaction Transaction(LOCTEXT("AddLayerTransaction", "Add Layer"));
						MixerTrack->Modify();

						// Compute next available row index
						int32 NextRowIndex = MixerTrack->ComputeNextAvailableRowIndex();

						// Create an empty layer at the next available row
						MixerTrack->GetOrCreateLayer(NextRowIndex);

						Sequencer->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::MovieSceneStructureItemAdded);
					}
				}))
			);
		}
		MenuBuilder.EndSection();
	}
	else
	{
		// Insert layer options - only show on layer rows
		const int32 CurrentLayerIndex = LayerExtension->GetRowIndex();

		MenuBuilder.BeginSection(NAME_None, LOCTEXT("LayerManagement_Label", "Layer Management"));
		{
			MenuBuilder.AddMenuEntry(
				LOCTEXT("InsertLayerAbove", "Insert Layer Above"),
				LOCTEXT("InsertLayerAbove_Tooltip", "Insert a new empty layer above this one"),
				FSlateIcon(),
				FUIAction(FExecuteAction::CreateLambda([WeakViewModel, WeakEditor, CurrentLayerIndex]()
				{
					TViewModelPtr<ITrackRowExtension>        LayerExt  = WeakViewModel.ImplicitPin();
					TViewModelPtr<FSequencerEditorViewModel> Editor    = WeakEditor.Pin();
					TSharedPtr<ISequencer>                   Sequencer = Editor ? Editor->GetSequencer() : nullptr;

					UMovieSceneAnimationMixerTrack* MixerTrack = LayerExt ? Cast<UMovieSceneAnimationMixerTrack>(LayerExt->GetParentTrack()) : nullptr;
					if (Sequencer && MixerTrack)
					{
						FScopedTransaction Transaction(LOCTEXT("InsertLayerAboveTransaction", "Insert Layer Above"));
						MixerTrack->Modify();

						MixerTrack->InsertLayer(CurrentLayerIndex);

						Sequencer->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::MovieSceneStructureItemsChanged);
					}
				}))
			);

			MenuBuilder.AddMenuEntry(
				LOCTEXT("InsertLayerBelow", "Insert Layer Below"),
				LOCTEXT("InsertLayerBelow_Tooltip", "Insert a new empty layer below this one"),
				FSlateIcon(),
				FUIAction(FExecuteAction::CreateLambda([WeakViewModel, WeakEditor, CurrentLayerIndex]()
				{
					TViewModelPtr<ITrackRowExtension>        LayerExt  = WeakViewModel.ImplicitPin();
					TViewModelPtr<FSequencerEditorViewModel> Editor    = WeakEditor.Pin();
					TSharedPtr<ISequencer>                   Sequencer = Editor ? Editor->GetSequencer() : nullptr;

					UMovieSceneAnimationMixerTrack* MixerTrack = LayerExt ? Cast<UMovieSceneAnimationMixerTrack>(LayerExt->GetParentTrack()) : nullptr;
					if (Sequencer && MixerTrack)
					{
						FScopedTransaction Transaction(LOCTEXT("InsertLayerBelowTransaction", "Insert Layer Below"));
						MixerTrack->Modify();

						MixerTrack->InsertLayer(CurrentLayerIndex + 1);

						Sequencer->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::MovieSceneStructureItemsChanged);
					}
				}))
			);
		}
		MenuBuilder.EndSection();
	}

	if (TViewModelPtr<ISectionOwnerExtension> SectionOwner = WeakViewModel.ImplicitPin())
	{ 
		TViewModelSubListIterator<FSectionModel> Sections = SectionOwner->GetSectionModels().IterateSubList<FSectionModel>();

		// Time warp entry (if applicable)
		if (Sections && Cast<UMovieSceneSkeletalAnimationSection>(Sections->GetSection()))
		{
			MenuBuilder.BeginSection(NAME_None, LOCTEXT("TimeWarp_Label", "Time Warp"));
			{
				FSequencerUtilities::MakeTimeWarpMenuEntry(MenuBuilder, Track);
			}
			MenuBuilder.EndSection();
		}
	}

	// Discover all item classes (sections and tracks) via Asset Registry
	FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");

	TSet<FTopLevelAssetPath> AllItemClasses;

	{
		// Get all sections
		FTopLevelAssetPath SectionClassPath(UMovieSceneSection::StaticClass());
		TSet<FTopLevelAssetPath> SectionClasses;
		AssetRegistryModule.Get().GetDerivedClassNames({ SectionClassPath }, TSet<FTopLevelAssetPath>(), SectionClasses);
		AllItemClasses.Append(SectionClasses);

		// Get all tracks
		FTopLevelAssetPath TrackClassPath(UMovieSceneTrack::StaticClass());
		TSet<FTopLevelAssetPath> TrackClasses;
		AssetRegistryModule.Get().GetDerivedClassNames({ TrackClassPath }, TSet<FTopLevelAssetPath>(), TrackClasses);
		AllItemClasses.Append(TrackClasses);
	}

	// Filter to only classes implementing the mixer item interface
	// Also exclude transition sections - they are created via the transition context menu, not the add menu
	for (auto It = AllItemClasses.CreateIterator(); It; ++It)
	{
		const UClass* Class = FSoftClassPath(It->ToString()).ResolveClass();
		if (!Class || Class->HasMetaData("Hidden") || !Class->ImplementsInterface(UMovieSceneAnimationMixerItemInterface::StaticClass()))
		{
			It.RemoveCurrent();
		}
		else if (Class->IsChildOf(UMovieSceneAnimTransitionSectionBase::StaticClass()))
		{
			// Transition sections are created via context menu, not the add menu
			It.RemoveCurrent();
		}
	}

	// Find all registered menu providers
	TArray<IMovieSceneAnimMixerItemMenuProvider*> Providers = IModularFeatures::Get().GetModularFeatureImplementations<IMovieSceneAnimMixerItemMenuProvider>(IMovieSceneAnimMixerItemMenuProvider::GetModularFeatureName());

	// Sort providers by priority (lower values appear first)
	Providers.Sort([](const IMovieSceneAnimMixerItemMenuProvider& A, const IMovieSceneAnimMixerItemMenuProvider& B)
	{
		return A.GetMixerItemMenuPriority() < B.GetMixerItemMenuPriority();
	});

	TSet<const UClass*> HandledClasses;

	TViewModelPtr<FSequencerEditorViewModel> Editor = WeakEditor.Pin();
	TSharedPtr<ISequencer> Sequencer = Editor ? Editor->GetSequencer() : nullptr;

	FViewModelPtr Model = WeakViewModel.Pin();
	TViewModelPtr<IObjectBindingExtension> ObjectBinding = Model ? Model->FindAncestorOfType<IObjectBindingExtension>() : nullptr;
	FGuid ObjectBindingGuid = ObjectBinding ? ObjectBinding->GetObjectGuid() : FGuid();

	TArray<FGuid> ObjectBindings;
	if (ObjectBindingGuid.IsValid())
	{
		ObjectBindings.Add(ObjectBindingGuid);
	}

	// Determine target row index for menu provider callbacks
	int32 TargetRowIndex = INDEX_NONE;
	bool bCanAddChildTracks = true;

	if (LayerExtension)
	{
		// Adding to a specific layer - use the layer's row index
		TargetRowIndex = LayerExtension->GetRowIndex();

		// Check if we can add child tracks (only if not on a non-empty layer)
		UMovieSceneAnimationMixerLayer* Layer = MixerTrack->GetLayer(TargetRowIndex);
		if (Layer && !Layer->IsEmpty())
		{
			bCanAddChildTracks = false;
		}
	}
	else
	{
		// Adding to the track model - use INDEX_NONE for auto-row assignment
		TargetRowIndex = INDEX_NONE;
	}

	// Animation items
	if (AllItemClasses.Num() > 0)
	{
		MenuBuilder.BeginSection(NAME_None, LOCTEXT("AnimationCategoryLabel", "Animation:"));

		// First, call all menu providers
		for (IMovieSceneAnimMixerItemMenuProvider* Provider : Providers)
		{
			if (Provider)
			{
				const UClass* HandledClass = Provider->GetHandledMixerItemClass();
				if (HandledClass)
				{
					// Skip child track providers if we can't add child tracks to this layer
					const bool bIsTrackProvider = HandledClass->IsChildOf(UMovieSceneTrack::StaticClass());
					if (bIsTrackProvider && !bCanAddChildTracks)
					{
						HandledClasses.Add(HandledClass);
						continue;
					}

					HandledClasses.Add(HandledClass);
					Provider->PopulateAddMixerItemMenu(MenuBuilder, ObjectBindings, MixerTrack, Sequencer, TargetRowIndex);
				}
			}
		}

		// Then, add generic entries for items without menu providers
		for (const FTopLevelAssetPath& ClassPath : AllItemClasses)
		{
			const UClass* Class = FSoftClassPath(ClassPath.ToString()).ResolveClass();
			if (!Class || HandledClasses.Contains(Class))
			{
				continue;
			}

			// Get display info from interface
			const UObject* CDO = Class->GetDefaultObject();
			const IMovieSceneAnimationMixerItemInterface* ItemInterface = Cast<IMovieSceneAnimationMixerItemInterface>(CDO);

			if (ItemInterface)
			{
				FText DisplayName = ItemInterface->GetDisplayName();
				if (DisplayName.IsEmpty())
				{
					DisplayName = Class->GetDisplayNameText();
				}

				FText Description = ItemInterface->GetDescription();
				if (Description.IsEmpty())
				{
					Description = Class->GetToolTipText();
				}

				// Determine if this is a section or track and use appropriate creation lambda
				bool bIsSection = Class->IsChildOf(UMovieSceneSection::StaticClass());
				bool bIsTrack = Class->IsChildOf(UMovieSceneTrack::StaticClass());

				if (bIsSection)
				{
					MenuBuilder.AddMenuEntry(
						DisplayName,
						Description,
						ItemInterface->GetIcon(),
						FUIAction(FExecuteAction::CreateLambda(CreateNewSection, ClassPath))
					);
				}
				else if (bIsTrack)
				{
					// Don't show child track options if adding to a non-empty layer
					if (bCanAddChildTracks)
					{
						MenuBuilder.AddMenuEntry(
							DisplayName,
							Description,
							ItemInterface->GetIcon(),
							FUIAction(FExecuteAction::CreateLambda(CreateNewChildTrack, ObjectBindingGuid, ClassPath))
						);
					}
				}
			}
		}

		MenuBuilder.EndSection();
	}

	// Add decoration/modifier menu entries for compatible decorations
	// For track-level: add decorations to the track itself
	// For layer-level: add decorations to the layer and its sections
	if (LayerExtension)
	{
		// Layer-level: get the layer and add its compatible decorations
		UMovieSceneAnimationMixerLayer* Layer = MixerTrack->GetLayer(LayerExtension->GetRowIndex());
		if (Layer)
		{
			SequencerHelpers::BuildDecorationMenu(MenuBuilder, Layer);

			// For single-section layers, also show decorations compatible with the section
			TArray<UMovieSceneSection*> LayerSections = Layer->GetSections();
			if (LayerSections.Num() == 1 && LayerSections[0])
			{
				SequencerHelpers::BuildDecorationMenu(MenuBuilder, LayerSections[0]);
			}
		}
	}
	else
	{
		// Track-level: add decorations to the track
		SequencerHelpers::BuildDecorationMenu(MenuBuilder, MixerTrack);
	}

	return MenuBuilder.MakeWidget();
}

void FAnimationMixerTrackEditor::HandleAddAnimationTrackMenuEntryExecute(TArray<FGuid> ObjectBindings)
{
	UMovieScene* MovieScene = GetFocusedMovieScene();

	if (MovieScene == nullptr)
	{
		return;
	}

	if (MovieScene->IsReadOnly())
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("AddAnimationTrack_Transaction", "Add Animation Track"));

	MovieScene->Modify();

	for (const FGuid& Guid : ObjectBindings)
	{
		FFindOrCreateTrackResult TrackResult = FindOrCreateTrackForObject(Guid, UMovieSceneAnimationMixerTrack::StaticClass());
		if (TrackResult.bWasCreated)
		{
			UMovieSceneAnimationMixerTrack* AnimTrack = CastChecked<UMovieSceneAnimationMixerTrack>(TrackResult.Track);
			AnimTrack->SetDisplayName(AnimTrack->GetDefaultDisplayName());
		}
	}
}

} // namespace UE::Sequencer

#undef LOCTEXT_NAMESPACE


