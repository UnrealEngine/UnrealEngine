// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "InteractiveToolBuilder.h"
#include "Tools/CharacterEditInteractiveTool.h"
#include "UObject/SoftObjectPath.h"
#include "MetaHumanGeometryExportInteractiveTool.generated.h"

class UMetaHumanGeometryExportTool;

UCLASS()
class UMetaHumanGeometryExportInteractiveToolProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Export", DisplayName = "Content Folder", meta = (ContentDir, ForceShowPluginContent))
	FDirectoryPath ProjectPath = { TEXT("/Game/MetaHumans") };

	UPROPERTY(EditAnywhere, Category = "Export", meta = (TransientToolProperty))
	FString BaseName;

	UPROPERTY(EditAnywhere, Category = "Export", DisplayName = "Head Skeletal Mesh")
	bool bHead = true;

	UPROPERTY(EditAnywhere, Category = "Export", DisplayName = "Body Skeletal Mesh")
	bool bBody = true;

	UPROPERTY(EditAnywhere, Category = "Export", meta = (GetOptions = "GetAppearanceOptions"))
	FString Appearance;

	UFUNCTION()
	TArray<FString> GetAppearanceOptions() const;

	UPROPERTY(Transient, meta = (TransientToolProperty))
	TArray<FString> AppearanceOptions;
};

UCLASS(MinimalAPI)
class UMetaHumanGeometryExportInteractiveToolBuilder : public UInteractiveToolBuilder
{
	GENERATED_BODY()

public:
	virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override;
	virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;
	FName ToolName;
	FName SkeletalMeshToolName;
	FText DisplayName;
};

UCLASS(MinimalAPI)
class UMetaHumanGeometryExportInteractiveTool : public UCharacterEditInteractiveTool
{
	GENERATED_BODY()

public:
	virtual void Setup() override;
	virtual void Shutdown(EToolShutdownType ShutdownType) override;
	METAHUMANTECHEDITINTERACTIVETOOLS_API bool CanExport(FText& OutReason) const;
	METAHUMANTECHEDITINTERACTIVETOOLS_API void Export();

	FText DisplayName;
	FName SkeletalMeshToolName;

	UPROPERTY()
	TObjectPtr<UMetaHumanGeometryExportInteractiveToolProperties> Properties;

private:
	virtual void OnPropertyModified(UObject* PropertySet, FProperty* Property) override;
	void InvalidateExportValidation();
	bool ValidateExport(FText& OutReason) const;

	mutable FText CachedExportReason;
	mutable bool bCachedCanExport = false;
	mutable bool bExportValidationDirty = true;

	UPROPERTY()
	TWeakObjectPtr<UMetaHumanGeometryExportTool> ExportTool;
};
