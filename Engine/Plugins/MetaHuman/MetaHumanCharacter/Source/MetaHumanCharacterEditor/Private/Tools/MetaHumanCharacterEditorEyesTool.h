// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InteractiveToolBuilder.h"
#include "SingleSelectionTool.h"
#include "MetaHumanCharacter.h"

#include "MetaHumanCharacterEditorEyesTool.generated.h"

UCLASS()
class UMetaHumanCharacterEditorEyesToolBuilder : public UInteractiveToolWithToolTargetsBuilder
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
class UMetaHumanCharacterEditorEyesToolProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:

	//~Begin UObject interface
	virtual bool CanEditChange(const FProperty* InProperty) const override;
	//~End UObject interface

	void CopyFrom(const FMetaHumanCharacterEyesSettings& InEyesSettings);
	void CopyTo(FMetaHumanCharacterEyesSettings& OutEyesSettings);

public:
	UPROPERTY(EditAnywhere, Category = "Presets", meta = (ShowOnlyInnerProperties))
	FMetaHumanCharacterPresetsEyesProperties Presets;

	UPROPERTY(EditAnywhere, Category = "Iris", meta = (ShowOnlyInnerProperties))
	FMetaHumanCharacterIrisEyesProperties Iris;

	UPROPERTY(EditAnywhere, Category = "Sclera", meta = (ShowOnlyInnerProperties))
	FMetaHumanCharacterScleraEyesProperties Sclera;
};

UCLASS()
class UMetaHumanCharacterEditorEyesTool : public USingleSelectionTool
{
	GENERATED_BODY()

public:
	/** Get the Eyes Tool properties. */
	UMetaHumanCharacterEditorEyesToolProperties* GetEyesToolProperties() const { return EyesProperties; }

	//~Begin USingleTargetWithSelectionTool interface
	virtual void Setup();
	virtual void Shutdown(EToolShutdownType InShutdownType);

	virtual bool HasCancel() const { return true; }
	virtual bool HasAccept() const { return true; }
	virtual bool CanAccept() const { return true; }

	virtual void OnPropertyModified(UObject* InPropertySet, FProperty* InProperty) override;
	//~End USingleTargetWithSelectionTool interface

private:

	void UpdateEyesSettings();

private:

	friend class FEyesToolCommandChange;

	/** Properties of the Eyes Tool. These are displayed in the details panel when the tool is activated. */
	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterEditorEyesToolProperties> EyesProperties;

	/** Keep track of previously set eyes settings */
	FMetaHumanCharacterEyesSettings PreviousEyesSettings;
	FMetaHumanCharacterEyesSettings OriginalEyesSettings;
};