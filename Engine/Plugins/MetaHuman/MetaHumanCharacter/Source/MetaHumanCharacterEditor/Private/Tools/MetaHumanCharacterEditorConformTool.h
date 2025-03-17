// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InteractiveToolBuilder.h"
#include "MetaHumanCharacterEditorSubTools.h"
#include "MetaHumanCharacterEditorSubsystem.h"

#include "MetaHumanCharacterEditorConformTool.generated.h"

UCLASS()
class UMetaHumanCharacterEditorConformToolBuilder : public UInteractiveToolWithToolTargetsBuilder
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

UENUM()
enum class EMetaHumanSeamAlignment : uint8
{
	// Body and head completely decoupled
	None,

	// Only the neck area is affected (change joint positions and neck vertices fade over a blend region)
	Minimal,

	// The neck area and the Neutral Pose can change (expression unaffected and might be suboptimal)
	Medium,

	// Full auto-rig, Neutral and all expressions likely to differ (any external DNA editing is lost)
	Default  UMETA(DisplayName = "Thorough (Default)")
};

UCLASS()
class UMetaHumanCharacterSeamManagementProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:

	UPROPERTY(EditAnywhere, Category = "Body and Head Alignment", meta = (DisplayName = "Seam Management"))
	EMetaHumanSeamAlignment SeamAlignment = EMetaHumanSeamAlignment::Default;

	UPROPERTY(EditAnywhere, Category = "Body and Head Alignment")
	bool bUpdateBodyToMatch = true;
};

UCLASS(Abstract)
class UMetaHumanCharacterImportSubToolBase : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:

	/** Returns true if all the conditions for the import operation to happen are valid */
	virtual bool CanImport() const PURE_VIRTUAL(UMetaHumanCharacterImportSubToolBase::CanImport(), { return false; });

	/** Perform the import operation */
	virtual void Import() PURE_VIRTUAL(UMetaHumanCharacterImportSubToolBase::Import(), {});

};

UCLASS()
class UMetaHumanCharacterImportDNAProperties : public UMetaHumanCharacterImportSubToolBase
{
	GENERATED_BODY()

public:

	UPROPERTY(EditAnywhere, Category = "File", meta = (FilePathFilter = "DNA file (*.dna)|*.dna"))
	FFilePath DNAFile;

	UPROPERTY(EditAnywhere, Category = "Import DNA Options", meta = (ShowOnlyInnerProperties))
	FImportFromDNAParams ImportOptions;

public:

	//~Begin UMetaHumanCharacterImportDNAProperties interface
	virtual bool CanImport() const override;
	virtual void Import() override;
	//~End UMetaHumanCharacterImportDNAProperties interface
};

UCLASS()
class UMetaHumanCharacterImportIdentityProperties : public UMetaHumanCharacterImportSubToolBase
{
	GENERATED_BODY()

public:

	UPROPERTY(EditAnywhere, Category = "Asset")
	TSoftObjectPtr<class UMetaHumanIdentity> MetaHumanIdentity;

	UPROPERTY(EditAnywhere, Category = "Import Identity Options", meta = (ShowOnlyInnerProperties))
	FImportFromIdentityParams ImportOptions;

public:

	//~Begin UMetaHumanCharacterImportDNAProperties interface
	virtual bool CanImport() const override;
	virtual void Import() override;
	//~End UMetaHumanCharacterImportDNAProperties interface
};

UCLASS()
class UMetaHumanCharacterImportTemplateProperties : public UMetaHumanCharacterImportSubToolBase
{
	GENERATED_BODY()

public:

	UPROPERTY(EditAnywhere, Category = "Asset", meta = (AllowedClasses = "/Script/Engine.StaticMesh, /Script/Engine.SkeletalMesh"))
	TSoftObjectPtr<UObject> Mesh;

	UPROPERTY(EditAnywhere, Category = "Import Template Options", meta = (ShowOnlyInnerProperties))
	FImportFromTemplateParams ImportOptions;

public:

	//~Begin UMetaHumanCharacterImportTemplateProperties interface
	virtual bool CanImport() const override;
	virtual void Import() override;
	//~End UMetaHumanCharacterImportTemplateProperties interface
};

UCLASS()
class UMetaHumanCharacterEditorConformTool : public UMetaHumanCharacterEditorToolWithSubTools
{
	GENERATED_BODY()

public:

	//~Begin UMetaHumanCharacterEditorToolWithSubTools interface
	virtual void Setup() override;
	virtual void Shutdown(EToolShutdownType InShutdownType) override;
	//~End UMetaHumanCharacterEditorToolWithSubTools interface

private:

	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterImportDNAProperties> ImportDNAProperties;

	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterImportIdentityProperties> ImportIdentityProperties;

	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterImportTemplateProperties> ImportTemplateProperties;

	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterSeamManagementProperties> SeamProperties;

};