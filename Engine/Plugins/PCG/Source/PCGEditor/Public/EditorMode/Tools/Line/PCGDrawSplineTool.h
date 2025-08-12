// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorMode/Tools/PCGInteractiveTool.h"
#include "EditorMode/Tools/PCGInteractiveToolBuilder.h"
#include "EditorMode/Tools/PCGInteractiveToolCommon.h"
#include "EditorMode/Tools/PCGInteractiveToolSettings.h"
#include "EditorMode/Tools/Helpers/PCGEdModeSceneQueryHelpers.h"

#include "BaseBehaviors/BehaviorTargetInterfaces.h"

#include "PCGDrawSplineTool.generated.h"

class USplineComponent;
class USingleClickOrDragInputBehavior;

UENUM(BlueprintType)
enum class EPCGDrawSplineDrawMode : uint8
{
	TangentDrag UMETA(ToolTip = "Click to place a point and then drag to set its tangent. Clicking without dragging will create sharp corners."),
	ClickAutoTangent UMETA(ToolTip = "Click and drag new points, with the tangent set automatically."),
	FreeDraw UMETA(ToolTip = "Drag to place multiple points, with spacing controlled by Min Point Spacing.")
};

UCLASS(BlueprintType)
class PCGEDITOR_API UPCGDrawSplineToolSettings : public UPCGInteractiveToolSettings
{
	GENERATED_BODY()

public:
	UPCGDrawSplineToolSettings();

	// ~Begin UPCGInteractiveToolSettings interface
	virtual FText GetToolTag() const override;
	/** Apply the results of the tool. */
	bool ApplyTool(UWorld* World, const USplineComponent* ToolSplineComponent, FText& OutWarning) const;
	virtual FSoftObjectPath GetDefaultGraph() const override;
	// ~End UPCGInteractiveToolSettings interface

	UPROPERTY(EditAnywhere, Category = "Spline")
	EPCGDrawSplineDrawMode DrawMode = EPCGDrawSplineDrawMode::TangentDrag;

	/** Minimum world distance to cover while free drawing before a point will be generated. */
	UPROPERTY(EditAnywhere, Category = "Spline", meta = (
			ClampMin = 0,
			UIMax = 1000,
			EditCondition = "DrawMode == EPCGDrawSplineDrawMode::FreeDraw",
			EditConditionHides))
	double MinPointSpacing = 200.0;

	/** The abstract target upon which to draw the spline. By default, it will be a raycast to the world. */
	UPROPERTY(EditAnywhere, Category = "Target", meta = (ShowOnlyInnerProperties))
	FPCGToolDrawTarget Target{};

	UPROPERTY(EditAnywhere, Category = "PCG", meta = (TransientToolProperty))
	FName SplineName;
};

UCLASS(Experimental)
class PCGEDITOR_API UPCGDrawSplineTool : public UPCGInteractiveTool, public IClickBehaviorTarget, public IClickDragBehaviorTarget
{
	GENERATED_BODY()

public:
	// ~Begin UInteractiveTool interface
	virtual void Setup() override;
	virtual void Shutdown(EToolShutdownType ShutdownType) override;
	virtual void OnTick(float DeltaTime) override;

	virtual bool HasCancel() const override { return true; }
	virtual bool HasAccept() const override { return true; }
	virtual bool CanAccept() const override;
	virtual void Render(IToolsContextRenderAPI* RenderAPI) override;
	// ~End UInteractiveTool interface

	// ~Begin UPCGInteractiveTool interface
	virtual void OnRefresh() override;
	virtual TSubclassOf<UPCGInteractiveToolSettings> GetSettingsClass() const override { return UPCGDrawSplineToolSettings::StaticClass(); }
	// ~End UPCGInteractiveTool interface

	// ~Begin IClickBehaviorTarget interface
	virtual FInputRayHit IsHitByClick(const FInputDeviceRay& ClickPosition) override;
	virtual void OnClicked(const FInputDeviceRay& ClickPosition) override;
	// ~End IClickBehaviorTarget interface

	// ~Begin IClickDragBehaviorTarget interface
	virtual FInputRayHit CanBeginClickDragSequence(const FInputDeviceRay& DragPosition) override;
	virtual void OnClickPress(const FInputDeviceRay& ClickPosition) override;
	virtual void OnClickDrag(const FInputDeviceRay& DragPosition) override;
	virtual void OnClickRelease(const FInputDeviceRay& ReleasePosition) override;
	virtual void OnTerminateDragSequence() override;
	// ~End IClickDragBehaviorTarget interface

	void SetIsSplineSurface(const bool bInIsSplineSurface) { bIsSplineSurface = bInIsSplineSurface; }

private:
	void AddSplinePoint(const FVector& HitLocation, const FVector& HitNormal) const;
	FVector GetNewPointNormal(const FVector& HitNormal) const;
	void ApplyToolInternal() const;

	UPROPERTY(Instanced)
	TObjectPtr<USingleClickOrDragInputBehavior> ClickOrDragBehavior = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<USplineComponent> WorkingSpline = nullptr;

	PCG::EditorMode::Scene::FViewRayParams CachedRayParams{};
	bool bIsSplineSurface = false;
	bool bDrawTangentForPreviousPoint = false;
	bool bFreeDrawPlacedPreviewPoint = false;
	int32 FreeDrawStrokeStartIndex = 0;
	double CachedMinPointSpacingSquared = 0;
};

UCLASS(Transient)
class PCGEDITOR_API UPCGDrawSplineToolBuilder : public UPCGInteractiveToolBuilder
{
	GENERATED_BODY()

public:
	virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override;
	virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;

	void SetIsSplineSurface(const bool bInIsSplineSurface) { bIsSplineSurface = bInIsSplineSurface; }

private:
	bool bIsSplineSurface = false;
};
