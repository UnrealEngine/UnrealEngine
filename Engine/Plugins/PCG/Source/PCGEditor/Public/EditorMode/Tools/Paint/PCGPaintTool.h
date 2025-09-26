// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGEdModeBrushBase.h"
#include "BaseBehaviors/KeyAsModifierInputBehavior.h"
#include "EditorMode/Tools/PCGInteractiveToolBuilder.h"
#include "EditorMode/Tools/PCGInteractiveToolSettings.h"
#include "ToolTargets/PrimitiveComponentToolTarget.h"
#include "PCGPaintTool.generated.h"

UCLASS()
class PCGEDITOR_API UPCGInteractiveToolSettings_PaintTool : public UPCGInteractiveToolSettings
{
	GENERATED_BODY()

public:
	UPCGInteractiveToolSettings_PaintTool();

	// ~Begin UPCGInteractiveToolSettings interface
	virtual FName GetToolTag() const override;
	virtual const UScriptStruct* GetWorkingDataType() const override;
	// ~End UPCGInteractiveToolSettings interface

	/** If false, will erase points on all paint data instances. */
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = "Paint")
	bool bErasePointsOfSelectedDataInstance = true;

	UPROPERTY(EditAnywhere, Category= "Raycast")
	FPCGRaycastFilterRuleCollection RaycastRuleCollection;
};

UCLASS(Transient)
class UPCGPaintTool : public UBaseBrushTool
{
	GENERATED_BODY()

public:
	// ~Begin UPCGInteractiveToolSettings interface
	virtual void Setup() override;
	virtual void Shutdown(EToolShutdownType ShutdownType) override;
	virtual bool HasAccept() const override;
	virtual bool CanAccept() const override;
	virtual bool HasCancel() const override;
	virtual void OnTick(float DeltaTime) override;
	// ~End UPCGInteractiveToolSettings interface

	virtual bool HitTest(const FRay& Ray, FHitResult& OutHit) override;
	
protected:
	virtual void OnClickPress(const FInputDeviceRay& PressPos) override;
	virtual void OnUpdateDrag(const FRay& Ray) override;
	
	virtual void SetupBrushStampIndicator() override;
	virtual void UpdateBrushStampIndicator() override;
	virtual void ShutdownBrushStampIndicator() override;
	
	/** This will be used as the brush base, if not specifying a radius directly */
	virtual double EstimateMaximumTargetDimension() override;
	
private:
	void AddSinglePointFromBrush();
	void TryDeletePointsFromBrush();
	
private:
	UPROPERTY(Transient)
	TObjectPtr<UPCGInteractiveToolSettings_PaintTool> ToolSettings;

	UPROPERTY(Transient)
	bool bPaintOnTick = false;

	UPROPERTY(Transient)
	bool bShiftPressedLastTick = false;

	UE::PCG::EditorMode::Scene::FViewRayParams CachedRayParams{};
};

UCLASS(Transient)
class UPCGPaintToolBuilder : public UPCGInteractiveToolWithToolTargetsBuilder
{
	GENERATED_BODY()

public:
	virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override;
	virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;
	virtual const FToolTargetTypeRequirements& GetTargetRequirements() const override;
};
