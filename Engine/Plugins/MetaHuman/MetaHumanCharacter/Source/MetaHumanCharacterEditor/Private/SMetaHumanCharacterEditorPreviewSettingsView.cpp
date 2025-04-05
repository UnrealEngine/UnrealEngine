// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMetaHumanCharacterEditorPreviewSettingsView.h"
#include "Misc/TransactionObjectEvent.h"
#include "PropertyEditorModule.h"
#include "Modules/ModuleManager.h"
#include "Widgets/SBoxPanel.h"
#include "Animation/AnimSequence.h"
#include "UObject/SoftObjectPtr.h"

#include <Features/IModularFeatures.h>
#include <LiveLinkTypes.h>
#include "ILiveLinkClient.h"

void SMetaHumanCharacterEditorPreviewSettingsView::Construct(const FArguments& InArgs)
{
	PreviewSceneDescription = InArgs._SettingsObject;

	// Create an options property view
	FPropertyEditorModule& EditModule = FModuleManager::Get().GetModuleChecked<FPropertyEditorModule>("PropertyEditor");

	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	DetailsViewArgs.bHideSelectionTip = true;
	DetailsViewArgs.DefaultsOnlyVisibility = EEditDefaultsOnlyNodeVisibility::Automatic;
	DetailsViewArgs.bShowOptions = false;
	DetailsViewArgs.bAllowMultipleTopLevelObjects = true;

	SettingsDetailsView = EditModule.CreateDetailView(DetailsViewArgs);

	check(PreviewSceneDescription);

	SettingsDetailsView->SetObject(PreviewSceneDescription.Get());
	

	ChildSlot
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.Padding(2.0f, 1.0f, 2.0f, 1.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				[
					SettingsDetailsView->AsShared()
				]
			]
		];
}

void SMetaHumanCharacterEditorPreviewSettingsView::AddReferencedObjects(FReferenceCollector& Collector)
{
	if(PreviewSceneDescription != nullptr)
	{
		Collector.AddReferencedObject(PreviewSceneDescription);
	}
}

FString SMetaHumanCharacterEditorPreviewSettingsView::GetReferencerName() const
{
	return FString("SMetaHumanCharacterEditorPreviewSettingsView");
}

// UMetaHumanCharacterEditorPreviewSceneDescription

void UMetaHumanCharacterEditorPreviewSceneDescription::PostTransacted(const FTransactionObjectEvent& TransactionEvent)
{
	Super::PostTransacted(TransactionEvent);

	if (TransactionEvent.GetEventType() == ETransactionObjectEventType::UndoRedo && TransactionEvent.HasPropertyChanges())
	{
		const TArray<FName>& PropertyNames = TransactionEvent.GetChangedProperties();
		for (const FName& PropertyName : PropertyNames)
		{
			// TODO: For undo/redo support, add similar code as the one in PostEditChangeProperty
		}
	}
}

FName UMetaHumanCharacterEditorPreviewSceneDescription::GetFirstLiveLinkSubject() const
{
	IModularFeatures& ModularFeatures = IModularFeatures::Get();
	if (ModularFeatures.IsModularFeatureAvailable(ILiveLinkClient::ModularFeatureName))
	{
		ILiveLinkClient& LiveLinkClient = ModularFeatures.GetModularFeature<ILiveLinkClient>(ILiveLinkClient::ModularFeatureName);

		TArray<FLiveLinkSubjectKey> SubjectKeys = LiveLinkClient.GetSubjects(/*bIncludeDisabledSubject*/false, /*bIncludeVirtualSubject*/false);
		if (!SubjectKeys.IsEmpty())
		{
			return SubjectKeys[0].SubjectName;
		}
	}

	return {};
}

void UMetaHumanCharacterEditorPreviewSceneDescription::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	
	const FName PropertyName = PropertyChangedEvent.MemberProperty->GetFName();
	const FName PropertyMemberName = PropertyChangedEvent.Property->GetFName();

	// Get current animations
	UAnimSequence* FaceAnim = FaceAnimation.AnimationType == EMetaHumanAnimationType::SpecificAnimation? FaceAnimation.FaceSpecificAnimation.Get() : FMetaHumanTemplateAnimationsMap::GetFaceTemplateAnimation(FaceAnimation.FaceTemplateAnimation);
	UAnimSequence* BodyAnim = BodyAnimation.AnimationType == EMetaHumanAnimationType::SpecificAnimation ? BodyAnimation.BodySpecificAnimation.Get() : FMetaHumanTemplateAnimationsMap::GetBodyTemplateAnimation(BodyAnimation.BodyTemplateAnimation);

	if (PropertyName == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorPreviewSceneDescription, AnimationController))
	{
		OnAnimationControllerChanged.ExecuteIfBound(AnimationController, FaceAnim, BodyAnim);

		// Auto-select the first LiveLink subject in case we haven't selected one yet.
		if (AnimationController == EMetaHumanCharacterAnimationController::LiveLink && LiveLinkSubjectName.Name.IsNone())
		{
			LiveLinkSubjectName = GetFirstLiveLinkSubject();
			OnLiveLinkSubjectChanged.ExecuteIfBound(LiveLinkSubjectName);
		}
	}
	
	if (PropertyName == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorPreviewSceneDescription, FaceAnimation))
	{
		if (PropertyMemberName == GET_MEMBER_NAME_CHECKED(FMetaHumanFaceAnimationSequenceOptions, FaceSpecificAnimation))
		{
			OnAnimationChanged.ExecuteIfBound(FaceAnimation.FaceSpecificAnimation, BodyAnim);
		}
		else
		{
			if (PropertyMemberName == GET_MEMBER_NAME_CHECKED(FMetaHumanFaceAnimationSequenceOptions, FaceTemplateAnimation))
			{
				OnAnimationChanged.ExecuteIfBound(FMetaHumanTemplateAnimationsMap::GetFaceTemplateAnimation(FaceAnimation.FaceTemplateAnimation), BodyAnim);
			}
			// We don't need else here because when AnimationType changes it only affects visibility
		}

		if(PropertyMemberName == GET_MEMBER_NAME_CHECKED(FMetaHumanFaceAnimationSequenceOptions, AnimationType))
		{
			OnAnimationChanged.ExecuteIfBound(FaceAnim, BodyAnim);
		}
	}

	if (PropertyName == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorPreviewSceneDescription, BodyAnimation))
	{
		if (PropertyMemberName == GET_MEMBER_NAME_CHECKED(FMetaHumanBodyAnimationSequenceOptions, BodySpecificAnimation))
		{
			OnAnimationChanged.ExecuteIfBound(FaceAnim, BodyAnimation.BodySpecificAnimation);
		}
		else
		{
			if (PropertyMemberName == GET_MEMBER_NAME_CHECKED(FMetaHumanBodyAnimationSequenceOptions, BodyTemplateAnimation))
			{
				OnAnimationChanged.ExecuteIfBound(FaceAnim, FMetaHumanTemplateAnimationsMap::GetBodyTemplateAnimation(BodyAnimation.BodyTemplateAnimation));
			}
		}

		if (PropertyMemberName == GET_MEMBER_NAME_CHECKED(FMetaHumanFaceAnimationSequenceOptions, AnimationType))
		{
			OnAnimationChanged.ExecuteIfBound(FaceAnim, BodyAnim);
		}
	}

	if (PropertyName == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorPreviewSceneDescription, PlayRate))
	{
		OnPlayRateChanged.ExecuteIfBound(PlayRate);
	}

	if (PropertyChangedEvent.Property->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorPreviewSceneDescription, LiveLinkSubjectName))
	{
		OnLiveLinkSubjectChanged.ExecuteIfBound(LiveLinkSubjectName);
	}

	if (PropertyChangedEvent.Property->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorPreviewSceneDescription, PreviewMaterialType))
	{
		OnPreviewModeChanged.ExecuteIfBound(PreviewMaterialType);
	}
}