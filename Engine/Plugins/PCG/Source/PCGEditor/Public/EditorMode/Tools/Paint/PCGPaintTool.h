// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGEdModeBrushBase.h"
#include "EditorMode/Tools/PCGInteractiveTool.h"
#include "EditorMode/Tools/PCGInteractiveToolBuilder.h"
#include "EditorMode/Tools/PCGInteractiveToolSettings.h"

#include "PCGPaintTool.generated.h"

UCLASS()
class PCGEDITOR_API UPCGPaintSettings : public UPCGInteractiveToolSettings
{
	GENERATED_BODY()

	UPCGPaintSettings(const FObjectInitializer& ObjectInitializer);

	// ~Begin UPCGInteractiveToolSettings interface
	virtual FText GetToolTag() const override;
	virtual FSoftObjectPath GetDefaultGraph() const override;
	// ~End UPCGInteractiveToolSettings interface

	bool ApplyTool(UWorld* World, FText& OutWarning) const;

public:
	UPROPERTY(EditAnywhere, Category = "Brush", Instanced, meta = (ShowOnlyInnerProperties))
	TObjectPtr<UPCGEdModeBrushBase> Brush = nullptr;
};

UCLASS(Transient)
class UPCGPaintTool : public UPCGInteractiveTool
{
	GENERATED_BODY()

public:
	// ~Begin UPCGInteractiveToolSettings interface
	virtual void Setup() override;
	virtual TSubclassOf<UPCGInteractiveToolSettings> GetSettingsClass() const override;
	virtual bool CanAccept() const override;
	// ~End UPCGInteractiveToolSettings interface

protected:
	virtual void ApplyToolInternal() const override {}
};

UCLASS(Transient)
class UPCGPaintToolBuilder : public UPCGInteractiveToolBuilder
{
	GENERATED_BODY()

public:
	virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override;
	virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;
};
