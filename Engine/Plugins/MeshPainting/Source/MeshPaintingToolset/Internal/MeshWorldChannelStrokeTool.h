// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "InteractiveToolBuilder.h"
#include "Internationalization/Text.h"
#include "Math/Ray.h"
#include "MeshPaintDabPlacement.h"
#include "MeshPaintStrokeToolBase.h"
#include "MeshPaintWorldChannel.h"
#include "MeshPaintWorldChannelStroke.h"
#include "MeshPaintWorldChannelTrace.h"
#include "Templates/PimplPtr.h"
#include "Templates/UniquePtr.h"
#include "UObject/ObjectMacros.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "MeshWorldChannelStrokeTool.generated.h"

#define UE_API MESHPAINTINGTOOLSET_API

class UMeshPaintChannelSet;
class UMeshWorldChannelStrokeTool;
class UTexture;
class UTexture2D;
class UWorld;

namespace UE::MeshPaintingCore
{
	class FMeshPaintSession;
}

UENUM()
enum class EMeshWorldChannelBrushOp : uint8
{
	Paint,
	Erase,
	/** Blurs the channel under the brush. */
	Smooth,
};

UCLASS(MinimalAPI)
class UMeshWorldChannelStrokeToolBuilder : public UInteractiveToolBuilder
{
	GENERATED_BODY()

public:
	/** No selection is needed. */
	UE_API virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override;
	UE_API virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;
};

UCLASS(MinimalAPI)
class UMeshWorldChannelStrokeToolProperties : public UMeshPaintStrokeBrushProperties
{
	GENERATED_BODY()

public:
	/** The channels to paint. */
	UPROPERTY(EditAnywhere, Category = Channel, meta = (DisplayPriority = 0))
	TObjectPtr<UMeshPaintChannelSet> ChannelSet;

	/** The channel to paint. */
	UPROPERTY(EditAnywhere, Category = Channel, meta = (GetOptions = "GetChannelNames", DisplayPriority = 0))
	FName Channel;

	/** Keeps adding paint while the brush is held still, as if it moved slowly over the spot. Flow and Strength apply as when moving, a lower Flow (about 0.2) gives a gradual build-up. */
	UPROPERTY(EditAnywhere, Category = Brush, meta = (DisplayPriority = 4))
	bool bAirbrush = false;

	/** How much of the stroke's opacity each dab adds, or how far each Smooth dab blurs. Lower values build up where the stroke overlaps itself. */
	UPROPERTY(EditAnywhere, Category = Brush, meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1", DisplayPriority = 4))
	float Flow = 0.5f;

	/** Distance between two dabs of a stroke, as a fraction of the brush radius. Lower values give a smoother stroke and cost more. */
	UPROPERTY(EditAnywhere, Category = Brush, meta = (DisplayName = "Spacing", UIMin = "0.05", UIMax = "2.0", ClampMin = "0.05", ClampMax = "2.0", DisplayPriority = 5))
	float DabSpacing = 0.25f;

	/** Shift swaps Paint and Erase. Fill sets the whole channel to 1, or to Target Value, in Paint, to 0 in Erase, and blurs it once in Smooth. */
	UPROPERTY(EditAnywhere, Category = Brush, meta = (DisplayPriority = 0))
	EMeshWorldChannelBrushOp Operation = EMeshWorldChannelBrushOp::Paint;

	/** Paint and Fill move the channel toward Target Value instead of toward 1. Erase still goes to 0. */
	UPROPERTY(EditAnywhere, Category = Brush, meta = (InlineEditConditionToggle))
	bool bUseTargetValue = false;

	/** The value Paint and Fill move the channel toward, as the Target Value of landscape painting. Strength sets how far a stroke goes. */
	UPROPERTY(EditAnywhere, Category = Brush, meta = (EditCondition = "bUseTargetValue", UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1", DisplayPriority = 2))
	float TargetValue = 1.0f;

	/** What the brush can land on. Paint goes to every surface under it either way. */
	UPROPERTY(EditAnywhere, Category = Channel, meta = (DisplayPriority = 1))
	EMeshPaintWorldChannelTraceFilter TraceFilter = EMeshPaintWorldChannelTraceFilter::UsesChannelTexture;

	UFUNCTION()
	TArray<FName> GetChannelNames() const;

	/** Largest radius, half the paintable area of the channel. Sets the range of the Radius slider. Kept up to date by the tool. */
	UPROPERTY(meta = (TransientToolProperty))
	float MaxRadius = 50000.0f;

	/** Smallest radius, a quarter of a texel of the channel rounded down to 1, 2 or 5 times a power of ten. Kept up to date by the tool. */
	UPROPERTY(meta = (TransientToolProperty))
	float MinRadius = 1.0f;

	/** Why the Trace Filter can't accept any hit, empty when it can. Shown as a warning icon beside it. Kept up to date by the tool. */
	UPROPERTY(meta = (TransientToolProperty))
	FText TraceFilterWarning;
};

/**
 * Paints a world channel of a UMeshPaintChannelSet: the brush is a disc in world XY, written to the channel's part of its
 * texture, on every surface under it. No selection is needed. A drag is one stroke and one undo step.
 */
UCLASS(MinimalAPI)
class UMeshWorldChannelStrokeTool : public UMeshPaintStrokeToolBase
{
	GENERATED_BODY()

public:
	UE_API UMeshWorldChannelStrokeTool();

	void SetWorld(UWorld* InWorld);

	// Begin UMeshPaintStrokeToolBase Interface.
	UE_API virtual void GetViewportVisualization(FMeshPaintViewportVisualization& OutVisualization) const override;
	/** Appends the textures of the channel set that have unsaved changes. */
	UE_API virtual void GetModifiedTexturesToSave(TArray<UObject*>& OutTexturesToSave) const override;
	virtual bool CanCycleTextures() const override { return true; }
	virtual void CycleTextures(const int32 InDirection) override { CycleChannels(InDirection); }
	virtual bool CanFill() const override { return true; }
	virtual void Fill() override { FillChannel(); }
	// End UMeshPaintStrokeToolBase Interface.

	/** Changes every texel of the channel, as one undo step: to the paint value in Paint, to 0 in Erase, blurred once in Smooth. Does nothing during a drag. */
	UE_API void FillChannel();

	/** Selects the previous or next channel of the channel set, wrapping around. */
	UE_API void CycleChannels(const int32 InDirection);

	/** The texture and mapping of the channel, for the World Channel view mode. The texture is the preview while it is shown. False without a paintable channel. */
	UE_API bool GetDisplayedChannel(UTexture*& OutTexture, UE::MeshPaintingCore::FMeshPaintWorldChannelMapping& OutMapping) const;

	//~ Begin UInteractiveTool Interface.
	UE_API virtual void Setup() override;
	UE_API virtual void Shutdown(EToolShutdownType ShutdownType) override;
	UE_API virtual void OnTick(float DeltaTime) override;
	UE_API virtual void OnPropertyModified(UObject* PropertySet, FProperty* Property) override;
	virtual bool HasCancel() const override { return false; }
	virtual bool HasAccept() const override { return false; }
	virtual bool CanAccept() const override { return false; }
	//~ End UInteractiveTool Interface.

	//~ Begin UMeshSurfacePointTool Interface.
	UE_API virtual FInputRayHit CanBeginClickDragSequence(const FInputDeviceRay& PressPos) override;
	UE_API virtual bool HitTest(const FRay& Ray, FHitResult& OutHit) override;
	UE_API virtual void OnBeginDrag(const FRay& Ray) override;
	UE_API virtual void OnUpdateDrag(const FRay& Ray) override;
	UE_API virtual void OnEndDrag(const FRay& Ray) override;
	UE_API virtual void OnCancelDrag() override;
	//~ End UMeshSurfacePointTool Interface.

protected:
	UE_API virtual double EstimateMaximumTargetDimension() override;
	UE_API virtual float GetMaxBrushRadius() const override;
	UE_API virtual float GetMinBrushRadius() const override;

private:
	/** Finds the channel, its texture and the hit filter again after a setting changed. */
	void RefreshChannel();
	/** Sets the Trace Filter warning of the properties: what RefreshChannel found, or that nothing is selected for Selected Only. */
	void UpdateTraceFilterWarning();
	bool CanPaint() const;
	FMeshPaintBrush MakeBrush() const;
	/** What Paint and Fill move the channel toward: 1, or Target Value when it is on. */
	float GetPaintValue() const;
	UE::MeshPaintingCore::EMeshPaintWorldChannelOp GetStrokeOp() const;
	void ApplyPendingInput(const bool bInEndOfStroke, const double InDeltaSeconds = 0.0);
	void EndStroke();
	void CancelStroke();

	UPROPERTY(Transient)
	TObjectPtr<UMeshWorldChannelStrokeToolProperties> ChannelProperties;

	TWeakObjectPtr<UWorld> TargetWorld;
	TWeakObjectPtr<UTexture2D> ChannelTexture;
	UE::MeshPaintingCore::FMeshPaintWorldChannelMapping Mapping;
	TUniquePtr<UE::MeshPaintingToolset::FMeshPaintWorldChannelHitFilter> HitFilter;
	/** Why the Trace Filter can't accept any hit in the world as RefreshChannel found it, empty when it can. */
	FText RefreshedTraceFilterWarning;

	/** Holds the preview. Lives from Setup to Shutdown. */
	TPimplPtr<UE::MeshPaintingCore::FMeshPaintSession> Session;
	TPimplPtr<UE::MeshPaintingCore::FMeshPaintWorldChannelStroke> Stroke;
	UE::MeshPaintingToolset::FMeshPaintStrokeTracer Tracer;
	UE::MeshPaintingToolset::FMeshPaintDabPlacer DabPlacer;
	UE::MeshPaintingToolset::FMeshPaintAirbrush Airbrush;
	/** The latest surface hit of the cursor during a drag, unset after a miss. */
	TOptional<FMeshPaintTraceHit> CursorHit;
	TArray<FRay> PendingRays;
	/** Shift was held when the drag started. */
	bool bStrokeInverted = false;
};

#undef UE_API
