// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanCharacterEditorExportToolBase.h"

#include "MetaHumanCharacterEditorExportTools.generated.h"

// DCC Export

UCLASS()
class UMetaHumanCharacterEditorDCCExportProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:

	UPROPERTY(EditAnywhere, Category = "DCC Export Options")
	FDirectoryPath ExternalPath;

	UPROPERTY(EditAnywhere, Category = "DCC Export Options")
	bool bBakeMakeUp = false;

	UPROPERTY(EditAnywhere, Category = "DCC Export Options")
	bool bCompressInZipFile = false;

	UPROPERTY(EditAnywhere, Category = "DCC Export Options", meta = (EditCondition = "bCompressInZipFile", EditConditionHides))
	FString ArchiveName;
};

UCLASS()
class UMetaHumanCharacterEditorDCCExportTool : public UMetaHumanCharacterEditorExportToolBase
{
	GENERATED_BODY()

protected:
	//~Begin UMetaHumanCharacterEditorExportToolBase interface
	virtual UInteractiveToolPropertySet* CreateExportProperties() override;
	virtual FText GetExportToolDisplayName() const override;
	//~End UMetaHumanCharacterEditorExportToolBase interface

public:
	//~Begin UMetaHumanCharacterEditorExportToolBase interface
	virtual FText GetExportButtonText() const override;
	virtual bool CanExport(FText& OutErrorMsg) const override;
	virtual void Export() const override;
	//~End UMetaHumanCharacterEditorExportToolBase interface
};

// DNA Export

UCLASS()
class UMetaHumanCharacterEditorDNAExportProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:

	UPROPERTY(EditAnywhere, Category = "DNA Export Options", meta = (ContentDir))
	FDirectoryPath ProjectPath{ TEXT("/Game/MetaHumans") };

	UPROPERTY(EditAnywhere, Category = "DNA Export Options", DisplayName = "DNA Head")
	bool bDNAHead = true;

	UPROPERTY(EditAnywhere, Category = "DNA Export Options", DisplayName = "DNA Body")
	bool bDNABody = true;
};

UCLASS()
class UMetaHumanCharacterEditorDNAExportTool : public UMetaHumanCharacterEditorExportToolBase
{
	GENERATED_BODY()

protected:

	//~Begin UMetaHumanCharacterEditorExportToolBase interface
	virtual UInteractiveToolPropertySet* CreateExportProperties() override;
	virtual FText GetExportToolDisplayName() const override;
	virtual FText GetExportButtonText() const override;
	//~End UMetaHumanCharacterEditorExportToolBase interface

public:
	//~Begin UMetaHumanCharacterEditorExportToolBase interface
	virtual bool CanExport(FText& OutErrorMsg) const override;
	virtual void Export() const override;
	//~End UMetaHumanCharacterEditorExportToolBase interface
};

// Geometry Export

UCLASS()
class UMetaHumanCharacterEditorGeometryExportProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:

	UPROPERTY(EditAnywhere, Category = "Geometry Export Options", meta = (ContentDir))
	FDirectoryPath ProjectPath{ TEXT("/Game/MetaHumans") };

	UPROPERTY(EditAnywhere, Category = "Skeletal Meshes")
	bool bHeadSkeletalMesh = true;

	UPROPERTY(EditAnywhere, Category = "Skeletal Meshes")
	bool bBodySkeletalMesh = true;

	UPROPERTY(EditAnywhere, Category = "Skeletal Meshes")
	bool bFullBodySkeletalMesh = false;
};

UCLASS()
class UMetaHumanCharacterEditorGeometryExportTool : public UMetaHumanCharacterEditorExportToolBase
{
	GENERATED_BODY()

protected:
	//~Begin UMetaHumanCharacterEditorExportToolBase interface
	virtual UInteractiveToolPropertySet* CreateExportProperties() override;
	virtual FText GetExportToolDisplayName() const override;
	//~End UMetaHumanCharacterEditorExportToolBase interface

public:
	//~Begin UMetaHumanCharacterEditorExportToolBase interface
	virtual FText GetExportButtonText() const override;
	virtual bool CanExport(FText& OutErrorMsg) const override;
	virtual void Export() const override;
	//~End UMetaHumanCharacterEditorExportToolBase interface
};

// Materials Export

UCLASS()
class UMetaHumanCharacterEditorMaterialsExportProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:

	UPROPERTY(EditAnywhere, Category = "Materials Export Options", meta = (ContentDir))
	FDirectoryPath ProjectPath{ TEXT("/Game/MetaHumans") };

	UPROPERTY(EditAnywhere, Category = "Materials Export Options", DisplayName = "External Path (Textures)")
	FDirectoryPath ExternalPathForTextures;

	UPROPERTY(EditAnywhere, Category = "Materials")
	bool bMaterialInstances = true;

	UPROPERTY(EditAnywhere, Category = "Materials", DisplayName = "Apply as Overrides")
	bool bMaterialsApplyAsOverrides = true;

	UPROPERTY(EditAnywhere, Category = "Textures")
	bool bUnbakedTextures = false;

	UPROPERTY(EditAnywhere, Category = "Textures", DisplayName = "Apply as Overrides")
	bool bTexturesApplyAsOverrides = false;

	UPROPERTY(EditAnywhere, Category = "Advanced")
	bool bAnimatedMapsAsDeltas = false;
};

UCLASS()
class UMetaHumanCharacterEditorMaterialsExportTool : public UMetaHumanCharacterEditorExportToolBase
{
	GENERATED_BODY()

protected:

	//~Begin UMetaHumanCharacterEditorExportToolBase interface
	virtual UInteractiveToolPropertySet* CreateExportProperties() override;
	virtual FText GetExportToolDisplayName() const override;
	virtual FText GetExportButtonText() const override;
	//~End UMetaHumanCharacterEditorExportToolBase interface
};
