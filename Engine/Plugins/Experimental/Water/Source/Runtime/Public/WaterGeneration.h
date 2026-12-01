// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "RenderGraphFwd.h"
#include "WaterStageType.h"
#include "Containers/ArrayView.h"
#include "Math/Vector4.h"

class FSceneView;
class FWaterGenerationContext;
class FWaterSceneParameters;
struct FWaterStageUpdateContext;
struct FWaterZoneViewVisibility;

/** Identifies one registration request, independently of its stage type. Default construction produces an invalid handle. */
class FWaterStageRegistrationHandle
{
public:
	FWaterStageRegistrationHandle() = default;

	/** A valid token does not imply that registration was accepted or that the stage is still registered. */
	bool IsValid() const { return Id != 0; }

	bool operator==(const FWaterStageRegistrationHandle& Other) const = default;

private:
	friend class FWaterRenderStageRegistry;

	explicit FWaterStageRegistrationHandle(uint64 InId) : Id(InId) {}

	/** Unique registration request ID; zero denotes an invalid handle. */
	uint64 Id = 0;
};

/** One step in water generation, such as displacement or foam, that prepares resources and generates output for rendering.
 *  The registry keeps stages in GetOrder() order; the water renderer calls their game-thread and render-thread methods. */
class IWaterRenderStage
{
public:
	virtual ~IWaterRenderStage() = default;
	virtual FWaterStageTypeId GetTypeId() const = 0;
	virtual int32 GetOrder() const = 0;

	/** Gather inputs before this family's render commands. Only access game-thread state; queue value snapshots for render-thread state.
	 *  Context references must not escape this call.
	 *  Do not register or unregister stages from this hook. */
	virtual void Update_GameThread(const FWaterStageUpdateContext& Context) {}

	/** Select output resources and transforms before bindings are built. Also runs without an atlas so stages can release dependent resources.
	 *  View uniform buffers and generated displacement data are not available yet. */
	virtual void Prepare_RenderThread(FRDGBuilder& GraphBuilder, const FWaterGenerationContext& Context) {}

	/** Fill this stage's per-view slots after preparation, also for reader-only families. ZoneIndex is the view's default zone, or INDEX_NONE.
	 *  Slots are initialized by the renderer; overwrite only this stage's fields, including disabled values. Do not retain the view or output. */
	virtual void BindView_RenderThread(const FSceneView& View, int32 ZoneIndex, TArrayView<FVector4f> OutViewSlots) const {}

	/** Fill this stage's scene resource bindings after preparation, also for reader-only families. Defaults are already bound.
	 *  Register resources with GraphBuilder so RDG tracks subsequent scene reads. Do not retain OutParameters. */
	virtual void BindScene_RenderThread(FRDGBuilder& GraphBuilder, FWaterSceneParameters& OutParameters) const {}

	/** Generate the prepared output after view initialization. Context and zone visibility are borrowed only for this call. */
	virtual void Render_RenderThread(FRDGBuilder& GraphBuilder, const FWaterGenerationContext& Context, TConstArrayView<FWaterZoneViewVisibility> ZoneViewVisibility) = 0;

private:
	template <typename StageType> friend class TWaterRenderStage;
	IWaterRenderStage() = default;
};

/** Binds a concrete final stage to its own type descriptor and class-defined order. */
template <typename StageType>
class TWaterRenderStage : public IWaterRenderStage
{
public:
	virtual FWaterStageTypeId GetTypeId() const override final { return GetWaterStageTypeId<StageType>(); }
	virtual int32 GetOrder() const override final { return StageType::Order; }

protected:
	/** Allow intermediate stage bases while retaining the concrete StageType identity. */
	TWaterRenderStage() = default;
};

