// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InteractiveToolBuilder.h"
#include "MetaHumanCharacterEditorSubTools.h"
#include "MetaHumanCharacterIdentity.h"
#include "MetaHumanCharacter.h"

#include "MetaHumanCharacterEditorHeadModelTool.generated.h"

UCLASS()
class UMetaHumanCharacterEditorHeadModelToolBuilder : public UInteractiveToolWithToolTargetsBuilder
{
	GENERATED_BODY()

public:

	//~Begin UInteractiveToolWithToolTargetsBuilder interface
	virtual bool CanBuildTool(const FToolBuilderState& InSceneState) const override;
	virtual UInteractiveTool* BuildTool(const FToolBuilderState& InSceneState) const override;
	//~End UInteractiveToolWithToolTargetsBuilder interface

protected:

	//~Begin UInteractiveToolWithToolTargetsBuilder interface
	virtual const FToolTargetTypeRequirements& GetTargetRequirements() const override;
	//~End UInteractiveToolWithToolTargetsBuilder interface
};


UCLASS()
class UMetaHumanCharacterEditorHeadModelToolProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:

	//~Begin UObject Interface
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual bool CanEditChange(const FProperty* InProperty) const override;
	//~End UObject Interface

	/**
	* Delegate that executes on EPropertyChangeType::ValueSet property change event, i.e. when a property
	* value has finished being updated
	*/
	DECLARE_DELEGATE_OneParam(FOnEyelashesPropertyValueSetDelegate, bool);
	FOnEyelashesPropertyValueSetDelegate OnEyelashesPropertyValueSetDelegate;

	/**
	* Delegate that executes on EPropertyChangeType::ValueSet property change event, i.e. when a property
	* value has finished being updated
	*/
	DECLARE_DELEGATE_OneParam(FOnTeethPropertyValueSetDelegate, bool);
	FOnTeethPropertyValueSetDelegate OnTeethPropertyValueSetDelegate;

	/**
	* Utility functions for copying to & from MetaHuman Character Head Model Settings and Head Model Tool Properties
	*/
	void CopyTo(FMetaHumanCharacterHeadModelSettings& OutHeadModelSettings);
	void CopyFrom(const FMetaHumanCharacterHeadModelSettings& InHeadModelSettings);

public:

	UPROPERTY(EditAnywhere, Category = "Eyelashes", meta = (ShowOnlyInnerProperties))
	FMetaHumanCharacterEyelashesProperties Eyelashes;

	UPROPERTY(EditAnywhere, Category = "Teeth", meta = (ShowOnlyInnerProperties))
	FMetaHumanCharacterTeethProperties Teeth;
};

UCLASS()
class UMetaHumanCharacterEditorHeadModelTool : public UMetaHumanCharacterEditorToolWithSubTools
{
	GENERATED_BODY()

public:
	/** Get the Head Model Tool properties. */
	UMetaHumanCharacterEditorHeadModelToolProperties* GetHeadModelProperties() const { return HeadModelProperties; }

	//~Begin UMetaHumanCharacterEditorToolWithSubTools interface
	virtual void Setup() override;
	virtual void Shutdown(EToolShutdownType InShutdownType) override;
	//~End UMetaHumanCharacterEditorToolWithSubTools interface

protected:
	void UpdateHeadModelState() const;

private:
	friend class FMetaHumanCharacterEditorHeadModelToolCommandChange;

	/** Properties of the HEad Model Tool. These are displayed in the details panel when the tool is activated. */
	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterEditorHeadModelToolProperties> HeadModelProperties;

	/** Keep track of previously set head model settings */
	FMetaHumanCharacterHeadModelSettings PreviousHeadModelSettings;
	FMetaHumanCharacterHeadModelSettings OriginalHeadModelSettings;

	/** Keep track of whether the tool applied any changes */
	bool bActorWasModified = false;
	bool bEyelashesVariantWasModified = false;
	bool bTeethVariantWasModified = false;

	/** 
	* The face state of the actor when the tool was activated
	* This is needed because Eyelashes and Teeth Type changes face geometry through FaceState.
	*/
	TSharedPtr<FMetaHumanCharacterIdentity::FState> FaceState;

};
