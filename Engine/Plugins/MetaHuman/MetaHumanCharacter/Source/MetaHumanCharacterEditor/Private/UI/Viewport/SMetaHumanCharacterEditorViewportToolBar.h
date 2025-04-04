// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SViewportToolBar.h"
#include "SEditorViewportViewMenuContext.h"
#include "Misc/EnumRange.h"
#include "IDetailCustomization.h"
#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterEditorSubsystem.h"

#include "SMetaHumanCharacterEditorViewportToolBar.generated.h"

// DECLARE_DELEGATE_OneParam(FOnEnvironmentChanged, EMetaHumanCharacterEnvironment);
// DECLARE_DELEGATE_OneParam(FOnEnvironmentLightRotationChanged, float InRotation);

//TODO: Need to separate these into different classes ( Viewport Tool and Customization or something like that, maybe even a new folder) 
// I will leave it here for now since we don't know what exact options we will have, but when I get to Camera and Rendering Options
// it will be good to have separate files for all of these things I think
UCLASS()
class UMetaHumanEnvironmentProperties : public UObject
{
	GENERATED_BODY()

public:
	//~Begin UObject interface
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	//~End UObject interface

	UPROPERTY(EditAnywhere, Category = "Studio")
	EMetaHumanCharacterEnvironment StudioEnvironment = EMetaHumanCharacterEnvironment::Studio;

	UPROPERTY(EditAnywhere, Category = "Studio", meta = (ClampMin = -270.0f, ClampMax = 270.0f))
	float LightRotation = 0.0f;

	UPROPERTY(EditAnywhere, Category = "Studio")
	bool bTonemapperEnabled = false;


	FOnStudioEnvironmentChanged OnEnvironmentValueChangedDelegate;
	FOnStudioLightRotationChanged OnEnvironmentLightRotationChangedDelegate;
	FOnStudioTonemapperOptionChanged OnTonemapperOptionChangedDelegate;

};

class FMetaHumanCharacterEnvironmentDetailsCustomization : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance()
	{
		return MakeShareable(new FMetaHumanCharacterEnvironmentDetailsCustomization);
	}

	virtual void CustomizeDetails(IDetailLayoutBuilder& InDetailBuilder) override;
};


class SMetaHumanCharacterEditorViewportToolBar : public SViewportToolBar
{
public:
	SLATE_BEGIN_ARGS(SMetaHumanCharacterEditorViewportToolBar) {}
		SLATE_ARGUMENT(TSharedPtr<class FMetaHumanCharacterViewportClient>, ToolbarsViewportClient)
		SLATE_ATTRIBUTE(EMetaHumanCharacterEnvironment, CharacterEnvironment)
		SLATE_ATTRIBUTE(float, LightRotation)
		SLATE_ATTRIBUTE(EMetaHumanCharacterLOD, CharacterLOD)
		SLATE_ATTRIBUTE(EMetaHumanCharacterCameraFrame, CameraFrame)
		SLATE_ATTRIBUTE(EMetaHumanCharacterRenderingQuality, RenderingQuality)
		SLATE_ATTRIBUTE(bool, TonemapperEnabled)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	FMetaHumanCharacterViewportClient* GetMetaHumanCharacterViewportClient() const;

protected:

	// TODO: When doing another pass and refactoring toolbar, maybe make a template button with menu for all of these instead of 
	// having the same functions for all, seems like more readable way to do it.   
	TSharedRef<SWidget> GenerateEnvironmentMenuButton();

	TSharedRef<SWidget> GenerateCameraMenuButton();

	TSharedRef<SWidget> GenerateLODMenuButton();

	TSharedRef<SWidget> GenerateRenderingQualityMenuButton();

	TSharedRef<SWidget> GenerateEnivonmentMenuContent();

	TSharedRef<SWidget> GenerateCameraMenuContent();

	TSharedRef<SWidget> GenerateLODMenuContent();

	TSharedRef<SWidget> GenerateRenderingQualityMenuContent();

	FText GetEnvironmentSelectedOption() const;

	FText GetCameraSelectedOption() const;

	FText GetLODSelectedOption() const;

	FText GetRenderingQualitySelectedOption() const;

	TObjectPtr<UMetaHumanEnvironmentProperties> EnvironmentProperties;

private:
	TAttribute<EMetaHumanCharacterEnvironment> SelectedEnvironment;
	TAttribute<float> LightRotation;
	TAttribute<bool> bTonemapperEnabled;

	TAttribute<EMetaHumanCharacterCameraFrame> CameraSelection;

	TAttribute<EMetaHumanCharacterLOD> LODSelection;

	TAttribute<EMetaHumanCharacterRenderingQuality> SelectedRenderingQuality;

	TSharedPtr<FMetaHumanCharacterViewportClient> ViewportClient;

};

