// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Widgets/SCompoundWidget.h"
#include "CoreMinimal.h"
#include "LiveLinkTypes.h"
#include "Animation/AnimSequence.h"
#include "UObject/SoftObjectPtr.h"
#include "MetaHumanCharacter.h"
#include "SMetaHumanCharacterEditorPreviewSettingsView.generated.h"

class UAnimSequence;

DECLARE_DELEGATE_TwoParams(FOnMetaHumanCharacterAnimationChanged, UAnimSequence*, UAnimSequence*)
DECLARE_DELEGATE_OneParam(FOnMetaHumanCharacterPlayRateChanged, float)
DECLARE_DELEGATE_OneParam(FOnMetaHumanCharacterLiveLinkSubjectChanged, FLiveLinkSubjectName)
DECLARE_DELEGATE_ThreeParams(FOnMetaHumanCharacterAnimationControllerChanged, EMetaHumanCharacterAnimationController, UAnimSequence*, UAnimSequence*)
DECLARE_DELEGATE_OneParam(FOnMetaHumanPreviewModeChanged, EMetaHumanCharacterSkinPreviewMaterial)

UENUM()
enum class EMetaHumanCharacterAnimationController : uint8
{
	None UMETA(DisplayName = "None"),
	AnimSequence UMETA(DisplayName = "AnimSequence"),
	LiveLink UMETA(DisplayName = "LiveLink")
};

UENUM()
enum class EMetaHumanAnimationType : uint8
{
	SpecificAnimation,
	TemplateAnimation
};

// Separated because of AnimationPoses ( still not added ) and because of the maps
UENUM()
enum class EMetaHumanTemplateFaceAnimationType : uint8
{
	BodyROM,
	FaceROM,
	Idle,
	AmazeA,
	AmazeB,
	AngerA,
	AngerB,
	FearA,
	FearB,
	HappyA,
	HappyB,
	SadA,
	SadB,
	AngerPose,
	FearPose,
	HappyPose,
	SadPose,
	SurprisePose
};

UENUM()
enum class EMetaHumanTemplateBodyAnimationType : uint8
{
	BodyROM,
	FaceROM,
	Idle,
	AmazeA,
	AmazeB,
	AngerA,
	AngerB,
	FearA,
	FearB,
	HappyA,
	HappyB,
	SadA,
	SadB
};

USTRUCT()
struct FMetaHumanFaceAnimationSequenceOptions
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Transient, Category = "Animation")
	EMetaHumanAnimationType AnimationType = EMetaHumanAnimationType::SpecificAnimation;

	UPROPERTY(EditAnywhere, Transient, Category = "AnimationOptions",meta = (EditCondition = "AnimationType == EMetaHumanAnimationType::SpecificAnimation", EditConditionHides))
	TObjectPtr<UAnimSequence> FaceSpecificAnimation;
	
	UPROPERTY(EditAnywhere, Transient, Category = "", meta = (EditCondition = "AnimationType == EMetaHumanAnimationType::TemplateAnimation", EditConditionHides))
	EMetaHumanTemplateFaceAnimationType FaceTemplateAnimation = EMetaHumanTemplateFaceAnimationType::FaceROM;
};

USTRUCT()
struct FMetaHumanBodyAnimationSequenceOptions
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Transient, Category = "Animation")
	EMetaHumanAnimationType AnimationType = EMetaHumanAnimationType::TemplateAnimation;


	UPROPERTY(EditAnywhere, Transient, Category = "AnimationOptions",meta = (EditCondition = "AnimationType == EMetaHumanAnimationType::SpecificAnimation", EditConditionHides))
	TObjectPtr<UAnimSequence> BodySpecificAnimation;
	
	UPROPERTY(EditAnywhere, Transient, Category = "", meta = (EditCondition = "AnimationType == EMetaHumanAnimationType::TemplateAnimation", EditConditionHides))
	EMetaHumanTemplateBodyAnimationType BodyTemplateAnimation = EMetaHumanTemplateBodyAnimationType::FaceROM;
};

class FMetaHumanTemplateAnimationsMap
{
public:

	static TMap<EMetaHumanTemplateBodyAnimationType, TSoftObjectPtr<UAnimSequence>>& GetBodyAnimationsMap()
	{
		static TMap<EMetaHumanTemplateBodyAnimationType, TSoftObjectPtr<UAnimSequence>> TemplateAnimationMap = 
		{
			{ EMetaHumanTemplateBodyAnimationType::BodyROM, TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/AnimationLibrary/Technical_Loops/BodyROM/ue_mh001_fmn_b_rom_body_f.ue_mh001_fmn_b_rom_body_f")))},
			{ EMetaHumanTemplateBodyAnimationType::FaceROM, TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/AnimationLibrary/Technical_Loops/FaceROM/ue_mh001_fmn_b_rom_face.ue_mh001_fmn_b_rom_face")))},
			{ EMetaHumanTemplateBodyAnimationType::Idle, TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/AnimationLibrary/Technical_Loops/Idle/ue_mh001_fmn_b_idle.ue_mh001_fmn_b_idle")))},
			{ EMetaHumanTemplateBodyAnimationType::AmazeA, TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/AnimationLibrary/Expression_Loops/AmazeA/ue_mh002_fmn_b_facialloop_surprise_m_s001.ue_mh002_fmn_b_facialloop_surprise_m_s001")))},
			{ EMetaHumanTemplateBodyAnimationType::AmazeB, TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/AnimationLibrary/Expression_Loops/AmazeB/ue_mh002_fmn_b_facialloop_surprise_m_s001.ue_mh002_fmn_b_facialloop_surprise_m_s001")))},
			{ EMetaHumanTemplateBodyAnimationType::AngerA, TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/AnimationLibrary/Expression_Loops/AngerA/ue_mh002_fmn_b_facialloop_angry_f_s001.ue_mh002_fmn_b_facialloop_angry_f_s001")))},
			{ EMetaHumanTemplateBodyAnimationType::AngerB, TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/AnimationLibrary/Expression_Loops/AngerB/ue_mh002_fmn_b_facialloop_angry_m_s001.ue_mh002_fmn_b_facialloop_angry_m_s001")))},
			{ EMetaHumanTemplateBodyAnimationType::FearA, TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/AnimationLibrary/Expression_Loops/FearA/ue_mh002_fmn_b_facialloop_fear_f_s001.ue_mh002_fmn_b_facialloop_fear_f_s001")))},
			{ EMetaHumanTemplateBodyAnimationType::FearB, TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/AnimationLibrary/Expression_Loops/FearB/ue_mh002_fmn_b_facialloop_fear_m_s001.ue_mh002_fmn_b_facialloop_fear_m_s001")))},
			{ EMetaHumanTemplateBodyAnimationType::HappyA, TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/AnimationLibrary/Expression_Loops/HappyA/ue_mh002_fmn_b_facialloop_happy_f_s001.ue_mh002_fmn_b_facialloop_happy_f_s001")))},
			{ EMetaHumanTemplateBodyAnimationType::HappyB, TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/AnimationLibrary/Expression_Loops/HappyB/ue_mh002_fmn_b_facialloop_happy_m_s001.ue_mh002_fmn_b_facialloop_happy_m_s001")))},
			{ EMetaHumanTemplateBodyAnimationType::SadA, TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/AnimationLibrary/Expression_Loops/SadA/ue_mh002_fmn_b_facialloop_sad_f_s001.ue_mh002_fmn_b_facialloop_sad_f_s001")))},
			{ EMetaHumanTemplateBodyAnimationType::SadB, TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/AnimationLibrary/Expression_Loops/SadB/ue_mh002_fmn_b_facialloop_sad_m_s001.ue_mh002_fmn_b_facialloop_sad_m_s001")))}
		};

		return TemplateAnimationMap;
	}

	static TMap<EMetaHumanTemplateFaceAnimationType, TSoftObjectPtr<UAnimSequence>>& GetFaceAnimationsMap()
	{
		static TMap<EMetaHumanTemplateFaceAnimationType, TSoftObjectPtr<UAnimSequence>> TemplateAnimationMap =
		{
			{ EMetaHumanTemplateFaceAnimationType::BodyROM, TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/AnimationLibrary/Technical_Loops/BodyROM/ue_mh001_fmn_f_rom_body_f.ue_mh001_fmn_f_rom_body_f")))},
			{ EMetaHumanTemplateFaceAnimationType::FaceROM, TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/AnimationLibrary/Technical_Loops/FaceROM/ue_mh001_fmn_rom_face.ue_mh001_fmn_rom_face")))},
			{ EMetaHumanTemplateFaceAnimationType::Idle, TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/AnimationLibrary/Technical_Loops/Idle/ue_mh001_fmn_f_idle.ue_mh001_fmn_f_idle")))},
			{ EMetaHumanTemplateFaceAnimationType::AmazeA, TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/AnimationLibrary/Expression_Loops/AmazeA/ue_mh002_fmn_f_facialloop_surprise_f_s001.ue_mh002_fmn_f_facialloop_surprise_f_s001")))},
			{ EMetaHumanTemplateFaceAnimationType::AmazeB, TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/AnimationLibrary/Expression_Loops/AmazeB/ue_mh002_fmn_f_facialloop_surprise_m_s001.ue_mh002_fmn_f_facialloop_surprise_m_s001")))},
			{ EMetaHumanTemplateFaceAnimationType::AngerA, TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/AnimationLibrary/Expression_Loops/AngerA/ue_mh002_fmn_f_facialloop_angry_f_s001.ue_mh002_fmn_f_facialloop_angry_f_s001")))},
			{ EMetaHumanTemplateFaceAnimationType::AngerB, TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/AnimationLibrary/Expression_Loops/AngerB/ue_mh002_fmn_f_facialloop_angry_m_s001.ue_mh002_fmn_f_facialloop_angry_m_s001")))},
			{ EMetaHumanTemplateFaceAnimationType::FearA, TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/AnimationLibrary/Expression_Loops/FearA/ue_mh002_fmn_f_facialloop_fear_f_s001.ue_mh002_fmn_f_facialloop_fear_f_s001")))},
			{ EMetaHumanTemplateFaceAnimationType::FearB, TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/AnimationLibrary/Expression_Loops/FearB/ue_mh002_fmn_f_facialloop_fear_m_s001.ue_mh002_fmn_f_facialloop_fear_m_s001")))},
			{ EMetaHumanTemplateFaceAnimationType::HappyA, TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/AnimationLibrary/Expression_Loops/HappyA/ue_mh002_fmn_f_facialloop_happy_f_s001.ue_mh002_fmn_f_facialloop_happy_f_s001")))},
			{ EMetaHumanTemplateFaceAnimationType::HappyB, TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/AnimationLibrary/Expression_Loops/HappyB/ue_mh002_fmn_f_facialloop_happy_m_s001.ue_mh002_fmn_f_facialloop_happy_m_s001")))},
			{ EMetaHumanTemplateFaceAnimationType::SadA, TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/AnimationLibrary/Expression_Loops/SadA/ue_mh002_fmn_f_facialloop_sad_f_s001.ue_mh002_fmn_f_facialloop_sad_f_s001")))},
			{ EMetaHumanTemplateFaceAnimationType::SadB, TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/AnimationLibrary/Expression_Loops/SadB/ue_mh002_fmn_f_facialloop_sad_m_s001.ue_mh002_fmn_f_facialloop_sad_m_s001")))},
			{ EMetaHumanTemplateFaceAnimationType::AngerPose, TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/AnimationLibrary/Facial_Poses/Anger/ue_mh002_fmn_f_gpf_anger_s001.ue_mh002_fmn_f_gpf_anger_s001")))},
			{ EMetaHumanTemplateFaceAnimationType::FearPose, TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/AnimationLibrary/Facial_Poses/Fear/ue_mh002_fmn_f_gpf_fear_s001.ue_mh002_fmn_f_gpf_fear_s001")))},
			{ EMetaHumanTemplateFaceAnimationType::HappyPose, TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/AnimationLibrary/Facial_Poses/Happy/ue_mh002_fmn_f_gpf_happy_s001.ue_mh002_fmn_f_gpf_happy_s001")))},
			{ EMetaHumanTemplateFaceAnimationType::SurprisePose, TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/AnimationLibrary/Facial_Poses/Surprise/ue_mh002_fmn_f_gpf_surprise_s001.ue_mh002_fmn_f_gpf_surprise_s001")))},
			{ EMetaHumanTemplateFaceAnimationType::SadPose, TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/AnimationLibrary/Facial_Poses/Sad/ue_mh002_fmn_f_gpf_sad_s001.ue_mh002_fmn_f_gpf_sad_s001")))}
		};

		return TemplateAnimationMap;
	}

	static UAnimSequence* GetBodyTemplateAnimation(EMetaHumanTemplateBodyAnimationType AnimationTemplate)
	{
		if(TSoftObjectPtr<UAnimSequence>* AnimSequence = GetBodyAnimationsMap().Find(AnimationTemplate))
		{
			return AnimSequence->LoadSynchronous();
		}

		return nullptr;
	}

	static UAnimSequence* GetFaceTemplateAnimation(EMetaHumanTemplateFaceAnimationType AnimationTemplate)
	{
		if (TSoftObjectPtr<UAnimSequence>* AnimSequence = GetFaceAnimationsMap().Find(AnimationTemplate))
		{
			return AnimSequence->LoadSynchronous();
		}

		return nullptr;
	}
};

UCLASS()
class UMetaHumanCharacterEditorPreviewSceneDescription : public UObject
{
public:
	GENERATED_BODY()

	UMetaHumanCharacterEditorPreviewSceneDescription() 
	{
		SetFlags(RF_Transactional);
	}

	// Have just one delegate and figure our what changed separetely?
	FOnMetaHumanCharacterAnimationChanged OnAnimationChanged;
	FOnMetaHumanCharacterPlayRateChanged OnPlayRateChanged;
	FOnMetaHumanCharacterLiveLinkSubjectChanged OnLiveLinkSubjectChanged;
	FOnMetaHumanCharacterAnimationControllerChanged OnAnimationControllerChanged;
	FOnMetaHumanPreviewModeChanged OnPreviewModeChanged;

	UPROPERTY(EditAnywhere, Category = "Animation")
	EMetaHumanCharacterAnimationController AnimationController = EMetaHumanCharacterAnimationController::AnimSequence;

	UPROPERTY(EditAnywhere, Transient, Category = "Animation", meta=(EditCondition = "AnimationController == EMetaHumanCharacterAnimationController::AnimSequence", EditConditionHides))
	FMetaHumanFaceAnimationSequenceOptions FaceAnimation;

	UPROPERTY(EditAnywhere, Transient, Category = "Animation", meta=(EditCondition = "AnimationController == EMetaHumanCharacterAnimationController::AnimSequence", EditConditionHides))
	FMetaHumanBodyAnimationSequenceOptions BodyAnimation;

	UPROPERTY(EditAnywhere, Transient, Category = "Animation", meta = (EditCondition = "AnimationController == EMetaHumanCharacterAnimationController::AnimSequence", EditConditionHides))
	float PlayRate = 1.0f;

	UPROPERTY(EditAnywhere, Transient, Category = "Animation", meta = (EditCondition = "AnimationController == EMetaHumanCharacterAnimationController::LiveLink", EditConditionHides))
	FLiveLinkSubjectName LiveLinkSubjectName;

	UPROPERTY(EditAnywhere, Category = "Material", DisplayName = "Preview Mode")
	EMetaHumanCharacterSkinPreviewMaterial PreviewMaterialType = EMetaHumanCharacterSkinPreviewMaterial::Default;

private:
	virtual void PostTransacted(const FTransactionObjectEvent& TransactionEvent) override;
	FName GetFirstLiveLinkSubject() const;

protected:

	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
};

class SMetaHumanCharacterEditorPreviewSettingsView :
    public SCompoundWidget , public FGCObject
{
public:
	SLATE_BEGIN_ARGS(SMetaHumanCharacterEditorPreviewSettingsView) {}
		SLATE_ARGUMENT(UMetaHumanCharacterEditorPreviewSceneDescription*, SettingsObject)
	SLATE_END_ARGS()

	/** Constructs the widget */
	void Construct(const FArguments& InArgs);

	/** FGCObject interface Begin*/
	virtual void AddReferencedObjects( FReferenceCollector& Collector ) override;
	virtual FString GetReferencerName() const override;
	/** FGCObject interface End*/

private:
	TObjectPtr<UMetaHumanCharacterEditorPreviewSceneDescription> PreviewSceneDescription;
	TSharedPtr<class IDetailsView> SettingsDetailsView;
};

