// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "UObject/ObjectMacros.h"
#include "Math/UnrealMathUtility.h"
#include "NiagaraPlatformSet.h"
#include "Delegates/DelegateBase.h"
#include "NiagaraSystemScalabilitySettings.generated.h"

/** Controls how cull proxies should be handled for a system. */
UENUM()
enum class ENiagaraCullProxyMode : uint32
{
	/** No cull proxy replaces culled systems. */
	None,
	/** A single simulation is used but rendered in place of all culled systems. This saves on simulation cost but can still incur significant render thread cost. */
	Instanced_Rendered,
	
	/** TODO: Some method of instancing that bypasses the need to fully re-render the system in each location. */
	//Instanced_NoRender,
	/** TODO: When we have baked simulations we could us these as cull proxies. */
	//BakedSimulation,
	/** TODO: Possible to get very cheap proxies using an impostor billboard using a pre-generated flipbook of the system using the Baker tool. */
	//FlipbookImpostor,
};

/** 
Simple linear ramp to drive scaling values. 
TODO: Replace with Curve that can baked down for fast eval and has good inline UI widgets.
*/
USTRUCT()
struct FNiagaraLinearRamp
{
	GENERATED_USTRUCT_BODY()
	
	UPROPERTY(EditAnywhere, Category = "Ramp")
	float StartX = 0.0f;
	
	UPROPERTY(EditAnywhere, Category = "Ramp")
	float StartY = 0.0f;
	
	UPROPERTY(EditAnywhere, Category = "Ramp")
	float EndX = 1.0f;
	
	UPROPERTY(EditAnywhere, Category = "Ramp")
	float EndY = 1.0f;

	inline float Evaluate(float X)const 
	{
		if (X <= StartX)
		{
			return StartY;
		}
		else if (X >= EndX)
		{
			return EndY;
		}

		float Alpha = (X - StartX) / (EndX - StartX);
		return FMath::Lerp(StartY, EndY, Alpha);
	}
	
	FNiagaraLinearRamp(float InStartX = 0.0f, float InStartY = 0.0f, float InEndX = 1.0f, float InEndY = 1.0f)
	: StartX(InStartX)
	, StartY(InStartY)
	, EndX(InEndX)
	, EndY(InEndY)
	{}
};

USTRUCT()
struct FNiagaraGlobalBudgetScaling
{
	GENERATED_USTRUCT_BODY()	
	
	FNiagaraGlobalBudgetScaling();

	/** Controls whether global budget based culling is enabled. */
	UPROPERTY(EditAnywhere, Category = "Scalability", meta = (InlineEditConditionToggle))
	uint32 bCullByGlobalBudget : 1;

	/** Controls whether we scale down the MaxDistance based on the global budget use. Allows us to increase aggression of culling when performance is poor. */
	UPROPERTY(EditAnywhere, Category = "Scalability", meta = (InlineEditConditionToggle))
	uint32 bScaleMaxDistanceByGlobalBudgetUse : 1;

	/** Controls whether we scale down the system instance counts by global budget usage. Allows us to increase aggression of culling when performance is poor. */
	UPROPERTY(EditAnywhere, Category = "Scalability", meta = (InlineEditConditionToggle))
	uint32 bScaleMaxInstanceCountByGlobalBudgetUse : 1;

	/** Controls whether we scale down the effect type instance counts by global budget usage. Allows us to increase aggression of culling when performance is poor. */
	UPROPERTY(EditAnywhere, Category = "Scalability", meta = (InlineEditConditionToggle))
	uint32 bScaleSystemInstanceCountByGlobalBudgetUse : 1;

	/** Effects will be culled if the global budget usage exceeds this fraction. A global budget usage of 1.0 means current global FX workload has reached it's max budget. Budgets are set by CVars under FX.Budget... */
	UPROPERTY(EditAnywhere, Category = "Scalability", meta = (EditCondition = "bCullByGlobalBudget", DisplayInScalabilityValuesBar))
	float MaxGlobalBudgetUsage;

	/** When enabled, MaxDistance is scaled down by the global budget use based on this curve. Allows us to cull more aggressively when performance is poor.	*/
	UPROPERTY(EditAnywhere, Category = "Budget Scaling", meta = (EditCondition = "bScaleMaxDistanceByGlobalBudgetUse", DisplayInScalabilityValuesBar))
	FNiagaraLinearRamp MaxDistanceScaleByGlobalBudgetUse;
	
	/** When enabled, Max Effect Type Instances is scaled down by the global budget use based on this curve. Allows us to cull more aggressively when performance is poor.	*/
	UPROPERTY(EditAnywhere, Category = "Budget Scaling", meta = (EditCondition = "bScaleMaxInstanceCountByGlobalBudgetUse", DisplayInScalabilityValuesBar))
	FNiagaraLinearRamp MaxInstanceCountScaleByGlobalBudgetUse;
	
	/** When enabled, Max System Instances is scaled down by the global budget use based on this curve. Allows us to cull more aggressively when performance is poor.	*/
	UPROPERTY(EditAnywhere, Category = "Budget Scaling", meta = (EditCondition = "bScaleSystemInstanceCountByGlobalBudgetUse", DisplayInScalabilityValuesBar))
	FNiagaraLinearRamp MaxSystemInstanceCountScaleByGlobalBudgetUse;
};

/** Scalability settings for Niagara Systems for a particular platform set (unless overridden). */
USTRUCT()
struct FNiagaraSystemVisibilityCullingSettings
{
	GENERATED_USTRUCT_BODY()

	FNiagaraSystemVisibilityCullingSettings();

	/** Controls whether we cull when not rendered. This includes all reasons for being not rendered such as view frustum, occlusion and hidden flags etc. As this requires feedback form the rendering system, it cannot be used for pre-culling. */
	UPROPERTY(EditAnywhere, Category = "Scalability", meta = (InlineEditConditionToggle))
	uint32 bCullWhenNotRendered : 1;

	/**
	Controls whether view frustum culling is enabled. Niagara can do it's own separate view frustum culling to give coarse visibility culling that does not depend directly on rendering like CullWhenNotRendered.
	This requires fixed bounds to be used in pre-culling.
	*/
	UPROPERTY(EditAnywhere, Category = "Scalability", meta = (InlineEditConditionToggle))
	uint32 bCullByViewFrustum : 1;

	/** If true and bCullByViewFrustum is enabled, we allow view frustum checks in pre-culling. Meaning we can cull off screen systems before they even spawn. */
	UPROPERTY(EditAnywhere, Category = "Scalability", meta = (EditCondition = "bCullByViewFrustum"))
	uint32 bAllowPreCullingByViewFrustum : 1;

	/** Effects will be culled if they go longer than this time outside the view frustum. */
	UPROPERTY(EditAnywhere, Category = "Scalability", meta = (EditCondition = "bCullByViewFrustum", DisplayInScalabilityValuesBar))
	float MaxTimeOutsideViewFrustum;

	/** Effects will be culled if they go longer than this time without being rendered. */
	UPROPERTY(EditAnywhere, Category = "Scalability", meta = (EditCondition = "bCullWhenNotRendered", DisplayInScalabilityValuesBar))
	float MaxTimeWithoutRender;
};

//////////////////////////////////////////////////////////////////////////

/** Scalability settings for Niagara Systems for a particular platform set (unless overridden). */
USTRUCT()
struct FNiagaraSystemScalabilitySettings
{
	GENERATED_USTRUCT_BODY()

	/** The platforms on which these settings are active (unless overridden). */
	UPROPERTY(EditAnywhere, Category = "Scalability")
	FNiagaraPlatformSet Platforms;

	/** Controls whether distance culling is enabled. */
	UPROPERTY(EditAnywhere, Category = "Scalability", meta = (InlineEditConditionToggle))
	uint32 bCullByDistance : 1;
	/** Controls whether we should cull systems based on how many instances with the same Effect Type are active. */
	UPROPERTY(EditAnywhere, Category = "Scalability", DisplayName = "Cull By Effect Type Instance Count", meta = (InlineEditConditionToggle))
	uint32 bCullMaxInstanceCount : 1;
	/** Controls whether we should cull systems based on how many instances of the system are active. */
	UPROPERTY(EditAnywhere, Category = "Scalability", DisplayName = "Cull By System Instance Count", meta = (InlineEditConditionToggle))
	uint32 bCullPerSystemMaxInstanceCount : 1;

	/** Effects of this type are culled beyond this distance. */
	UPROPERTY(EditAnywhere, Category = "Scalability", meta = (EditCondition = "bCullByDistance", DisplayInScalabilityValuesBar))
	float MaxDistance;

	/** Deprecated visibility culling property. Moved into FNiagaraSystemVisibilityCullingSettings. */
	UPROPERTY()
	uint32 bCullByMaxTimeWithoutRender_DEPRECATED : 1;

	/** 
	Effects of this type will be culled when total active instances using this same EffectType exceeds this number. 
	If the effect type has a significance handler, instances are sorted by their significance and only the N most significant will be kept. The rest are culled.
	If it does not have a significance handler, instance count culling will be applied at spawn time only. New FX that would exceed the counts are not spawned/activated.
	*/
	UPROPERTY(EditAnywhere, Category = "Scalability", DisplayName = "Max Effect Type Instances", meta = (EditCondition = "bCullMaxInstanceCount", DisplayInScalabilityValuesBar))
	int32 MaxInstances;

	/**
	Effects of this type will be culled when total active instances of the same NiagaraSystem exceeds this number. 
	If the effect type has a significance handler, instances are sorted by their significance and only the N most significant will be kept. The rest are culled.
	If it does not have a significance handler, instance count culling will be applied at spawn time only. New FX that would exceed the counts are not spawned/activated.
	*/
	UPROPERTY(EditAnywhere, Category = "Scalability", meta = (EditCondition = "bCullPerSystemMaxInstanceCount", DisplayInScalabilityValuesBar))
	int32 MaxSystemInstances;

	/** Deprecated visibility culling property. Moved into FNiagaraSystemVisibilityCullingSettings. */
	UPROPERTY()
	float MaxTimeWithoutRender_DEPRECATED;

	/** Controls what, if any, proxy will be used in place of culled systems.  */
	UPROPERTY(EditAnywhere, Category = "Scalability", meta = (DisplayInScalabilityValuesBar))
	ENiagaraCullProxyMode CullProxyMode = ENiagaraCullProxyMode::None;

	/** 
	Limit on the number of proxies that can be used at once per system.
	While much cheaper than full FX instances, proxies still incur some cost so must have a limit.
	When significance information is available using a significance handler, the most significance proxies will be kept up to this limit.
	*/
	UPROPERTY(EditAnywhere, Category = "Scalability", meta = (EditCondition = "CullProxyMode != ENiagaraCullProxyMode::None", DisplayInScalabilityValuesBar))
	int32 MaxSystemProxies = 32;
	
	/** Settings controlling how systems are culled by visibility. */
	UPROPERTY(EditAnywhere, Category = "Scalability", meta = (DisplayInScalabilityValuesBar))
	FNiagaraSystemVisibilityCullingSettings VisibilityCulling;

	/** Settings related to scaling down FX based on the current budget usage. */
	UPROPERTY(EditAnywhere, Category = "Scalability", meta = (DisplayInScalabilityValuesBar))
	FNiagaraGlobalBudgetScaling BudgetScaling;
	
	NIAGARA_API FNiagaraSystemScalabilitySettings();

	NIAGARA_API void Clear();
	NIAGARA_API void PostLoad(int32 Version);
};
