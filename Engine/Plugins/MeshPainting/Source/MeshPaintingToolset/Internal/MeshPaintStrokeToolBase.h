// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BaseTools/MeshSurfacePointTool.h"
#include "InteractiveTool.h"
#include "Math/Vector.h"
#include "MeshPaintVisualize.h"
#include "MeshPaintWorldChannel.h"
#include "Misc/Optional.h"
#include "Templates/SubclassOf.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "MeshPaintStrokeToolBase.generated.h"

#define UE_API MESHPAINTINGTOOLSET_API

class FCanvas;
class IToolsContextRenderAPI;
class UBrushStampIndicator;
class ULocalTwoAxisPropertyEditInputBehavior;
class UTexture;

/** Brush settings shared by the stroke based paint tools. */
UCLASS(MinimalAPI)
class UMeshPaintStrokeBrushProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:
	/** Radius of the brush, in world units. Reset sets it for the size of the selected meshes. */
	UPROPERTY(EditAnywhere, Category = Brush, meta = (DisplayName = "Radius", UIMin = "1", UIMax = "1000", ClampMin = "0.1", ClampMax = "50000", DisplayPriority = 1))
	float Radius = 10.0f;

	/** Opacity of the stroke. */
	UPROPERTY(EditAnywhere, Category = Brush, meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1", DisplayPriority = 2))
	float Strength = 1.0f;

	/** How sharp the edge of the round brush is. */
	UPROPERTY(EditAnywhere, Category = Brush, meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1", DisplayPriority = 3))
	float Hardness = 0.5f;

	/** Radius was set once, from the size of the paint targets or by the user. Saved with the other settings. */
	UPROPERTY()
	bool bRadiusInitialized = false;

	/** Radius suggested for the current paint targets, what the reset of Radius sets. Kept up to date by the tool. */
	UPROPERTY(meta = (TransientToolProperty))
	float SuggestedRadius = 10.0f;
};

/** Where the brush last touched the paint targets, in hover or in a drag. */
struct FMeshPaintBrushStamp
{
	FVector WorldPosition = FVector::ZeroVector;
	FVector WorldNormal = FVector::UpVector;
	float Radius = 0.0f;
	/** Distance along the cursor ray to the hit. Scales the radius drag of the B key. */
	double HitDistance = 0.0;
};

/** What the viewport shows while a tool is active, see UMeshPaintStrokeToolBase::GetViewportVisualization. */
struct FMeshPaintViewportVisualization
{
	EMeshPaintVisualizePaintMode::Type PaintMode = EMeshPaintVisualizePaintMode::VertexColor;
	/** The texture shown by the texture asset and world channel modes. Null shows nothing. */
	UTexture* Texture = nullptr;
	int32 UVChannel = 0;
	/** Set by a world channel tool, the channels it writes and the projection come from it. */
	TOptional<UE::MeshPaintingCore::FMeshPaintWorldChannelMapping> WorldChannel;
};

/**
 * Base of the stroke based paint tools: a world radius, strength and hardness brush with its indicator,
 * the six brush hotkeys, the B key drag for radius and strength, and the settings kept for the editor session.
 */
UCLASS(MinimalAPI, Abstract)
class UMeshPaintStrokeToolBase : public UMeshSurfacePointTool
{
	GENERATED_BODY()

public:
	UE_API UMeshPaintStrokeToolBase();

	// Begin UInteractiveTool Interface.
	UE_API virtual void Setup() override;
	UE_API virtual void Shutdown(EToolShutdownType ShutdownType) override;
	UE_API virtual void Render(IToolsContextRenderAPI* RenderAPI) override;
	UE_API virtual void DrawHUD(FCanvas* Canvas, IToolsContextRenderAPI* RenderAPI) override;
	UE_API virtual void RegisterActions(FInteractiveToolActionSet& ActionSet) override;
	// End UInteractiveTool Interface.

	// Begin UMeshSurfacePointTool Interface.
	UE_API virtual void OnBeginDrag(const FRay& Ray) override;
	UE_API virtual void OnUpdateDrag(const FRay& Ray) override;
	UE_API virtual bool OnUpdateHover(const FInputDeviceRay& DevicePos) override;
	// End UMeshSurfacePointTool Interface.

	UE_API void IncreaseBrushRadiusAction();
	UE_API void DecreaseBrushRadiusAction();
	UE_API void IncreaseBrushStrengthAction();
	UE_API void DecreaseBrushStrengthAction();
	UE_API void MakeBrushSofterAction();
	UE_API void MakeBrushHarderAction();

	// What the mode asks the active tool. The defaults are for a tool without the feature.

	/** What the viewport shows while the tool is active. */
	virtual void GetViewportVisualization(FMeshPaintViewportVisualization& OutVisualization) const {}

	/** Whether the tool can still paint the current selection. The mode ends it when not. */
	virtual bool IsValidForSelection() const { return true; }

	/** Appends the textures with unsaved changes, for the Save action. */
	virtual void GetModifiedTexturesToSave(TArray<UObject*>& OutTextures) const {}

	virtual bool CanCycleTextures() const { return false; }
	/** Goes to the next (1) or previous (-1) texture or channel the tool paints. */
	virtual void CycleTextures(const int32 InDirection) {}

	virtual bool CanFill() const { return false; }
	/** Fills what the tool paints on the selection, as one undo step. */
	virtual void Fill() {}

	virtual bool CanSwapColors() const { return false; }
	/** Swaps the paint color and the erase color. */
	virtual void SwapColors() {}

protected:
	/** Largest dimension of the paint targets, gives the first radius. */
	UE_API virtual double EstimateMaximumTargetDimension();

	/** Largest radius the radius hotkeys and the radius drag set. */
	UE_API virtual float GetMaxBrushRadius() const;

	/** Smallest radius the radius drag sets. The hotkeys never go below 1 either. */
	UE_API virtual float GetMinBrushRadius() const;

	/** Records where a hit of the brush landed, for the indicator and the radius drag. */
	UE_API void UpdateBrushStamp(FVector const& InWorldPosition, FVector const& InWorldNormal, const double InHitDistance);

	/** Recomputes the suggested radius from EstimateMaximumTargetDimension. Call when the paint targets change and there is at least one. */
	UE_API void UpdateSuggestedRadius();

	UPROPERTY(Transient)
	TObjectPtr<UMeshPaintStrokeBrushProperties> BrushProperties;

	/** Class of BrushProperties, set by the constructor of a derived tool. */
	UPROPERTY(Transient)
	TSubclassOf<UMeshPaintStrokeBrushProperties> PropertyClass;

	UPROPERTY(Transient)
	TObjectPtr<UBrushStampIndicator> BrushStampIndicator;

	FMeshPaintBrushStamp LastBrushStamp;

private:
	void SetupBrushStampIndicator();
	void UpdateBrushStampIndicator();
	void ShutdownBrushStampIndicator();
	void SetupBrushEditBehavior();
	void NotifyBrushPropertyChanged(const FName InPropertyName);
	bool IsEditingBrush() const;

	/** Owned by the input behavior set of the tool. */
	TWeakObjectPtr<ULocalTwoAxisPropertyEditInputBehavior> BrushEditBehavior;
};

#undef UE_API
