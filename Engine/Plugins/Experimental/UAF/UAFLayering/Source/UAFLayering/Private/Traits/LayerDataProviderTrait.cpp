// Copyright Epic Games, Inc. All Rights Reserved.

#include "Traits/LayerDataProviderTrait.h"

#include "UAFLayerStack.h"
#include "UAFLogging.h"
#include "RewindDebugger/UAFLayeringTrace.h"
#include "TraitCore/NodeInstance.h"

namespace UE::UAF
{
	AUTO_REGISTER_ANIM_TRAIT(FLayerDataProviderTrait)

	#define TRAIT_INTERFACE_ENUMERATOR(GeneratorMacro) \
	GeneratorMacro(IContinuousBlend) \
	GeneratorMacro(IUpdate) \
	GeneratorMacro(IHierarchy) \
	
	GENERATE_ANIM_TRAIT_IMPLEMENTATION(FLayerDataProviderTrait, TRAIT_INTERFACE_ENUMERATOR, NULL_ANIM_TRAIT_INTERFACE_ENUMERATOR, NULL_ANIM_TRAIT_EVENT_ENUMERATOR)
	#undef TRAIT_INTERFACE_ENUMERATOR
	
	void FLayerDataProviderTrait::FInstanceData::Construct(const FExecutionContext& Context, const FTraitBinding& Binding)
	{
		const FSharedData* SharedData = Binding.GetSharedData<FSharedData>();
		const FUAFLayerProperties& LayerProperties = SharedData->LayerProperties;
		
		// Cached the asset instance to resolve bindings 
		if (const FNodeInstance* NodeInstance = Binding.GetTraitPtr().GetNodeInstance())
		{
			OwningAssetInstance = &NodeInstance->GetOwner();
		}
		
		// Resolve bindings to be setup with our starting values
		bLayerEnabled = LayerProperties.LayerEnabled.GetValue(OwningAssetInstance);
		TargetLayerWeight = LayerProperties.DesiredLayerWeight.GetValue(OwningAssetInstance);
		EffectiveLayerWeight = LayerProperties.DesiredLayerWeight.GetValue(OwningAssetInstance);
		LayerBlendInTime = LayerProperties.BlendInTime.GetValue(OwningAssetInstance);
		LayerBlendOutTime = LayerProperties.BlendOutTime.GetValue(OwningAssetInstance);
		
		if (UCurveFloat* BoundCurve = LayerProperties.BlendCurve.GetValue<UCurveFloat>(OwningAssetInstance))
		{
			AlphaBlend.SetBlendOption(EAlphaBlendOption::Custom);
			AlphaBlend.SetCustomCurve(BoundCurve);
		}
		else
		{
			AlphaBlend.SetBlendOption(LayerProperties.BlendOption.GetValue<EAlphaBlendOption>(OwningAssetInstance));
		}

		if (bLayerEnabled)
		{
			AlphaBlend.SetBlendTime(LayerBlendInTime); 
			AlphaBlend.SetValueRange(0.0f, TargetLayerWeight);
		}
		else
		{
			AlphaBlend.SetBlendTime(LayerBlendOutTime); 
			AlphaBlend.SetValueRange(TargetLayerWeight, 0.0f);
		}
		
		AlphaBlend.SetAlpha(1.0f);
		
		if (SharedData->bCreateCacheInput)
		{
			FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
			if (!InstanceData->CacheOnlyInput.IsValid())
			{
				InstanceData->CacheOnlyInput = Context.AllocateNodeInstance(Binding, SharedData->CacheOnlyInput);
			}
		}
	}
	
	void FLayerDataProviderTrait::PostUpdate(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const
	{
		const FSharedData* SharedData = Binding.GetSharedData<FSharedData>();
		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		
		// Check if any data has changed and handle it accordingly (e.g. override existing data or blend them) 
		{
			const FUAFLayerProperties& LayerData = SharedData->LayerProperties;
			
			// Update desired layer weight if it has changed 
			UpdateTargetLayerWeight(InstanceData, LayerData);
		
			// Update Blend In/Out times if they have changed 
			UpdateLayerBlendTimes(InstanceData, LayerData);
		
			// Check if the layer enabled flag has changed and handle it if so 
			HandleLayerActivation(InstanceData, LayerData);
		}
		
		// After any relevant blend data has been updated we can update the blend itself 
		InstanceData->AlphaBlend.Update(TraitState.GetDeltaTime());
		
		// Update the cached effective layer weight post blend update 
		InstanceData->EffectiveLayerWeight = InstanceData->AlphaBlend.GetBlendedValue();
		
#if UAF_TRACE_ENABLED
		// Traces layer information to display in the rewind debugger 
		TraceLayer(Context, Binding);
#endif
		
		IUpdate::PostUpdate(Context, Binding, TraitState);
	}
	
	void FLayerDataProviderTrait::UpdateTargetLayerWeight(FInstanceData* InstanceData, const FUAFLayerProperties& LayerData) const
	{
		if (InstanceData == nullptr)
		{
			UE_LOGF(LogAnimation, Error, "Layer Weight could not be resolved - Instance Data was null.");
			return;
		}
		
		// Get the desired layer weight from the layer weight binding
		const float DesiredLayerWeight = LayerData.DesiredLayerWeight.GetValue(InstanceData->OwningAssetInstance);
		if (DesiredLayerWeight != InstanceData->TargetLayerWeight)
		{
			InstanceData->TargetLayerWeight = DesiredLayerWeight;
			
			// Update the layer weight blend to take into account the changed layer weight 
			if (InstanceData->AlphaBlend.IsComplete())
			{
				// If we are fully blended in with no active blend, set the weight directly 
				if (InstanceData->AlphaBlend.GetDesiredValue() > 0.0f)
				{
					InstanceData->AlphaBlend.SetDesiredValue(InstanceData->TargetLayerWeight);
					InstanceData->AlphaBlend.SetAlpha(1.0f);
				}
			}
			else
			{
				// If we are currently blending in, we have to adjust the value range 
				if (InstanceData->AlphaBlend.GetDesiredValue() > 0.0f)
				{
					InstanceData->AlphaBlend.SetValueRange(0.0f, InstanceData->TargetLayerWeight);
				}
				else
				{
					InstanceData->AlphaBlend.SetValueRange(InstanceData->TargetLayerWeight, 0.0f);
				}
			}
		}
	}
	
	void FLayerDataProviderTrait::UpdateLayerBlendTimes(FInstanceData* InstanceData, const FUAFLayerProperties& LayerData) const
	{
		if (InstanceData == nullptr)
		{
			UE_LOGF(LogAnimation, Error, "Layer blend times could not be resolved - Instance Data was null.");
			return;
		}
		
		// Update Layer Blend In Time 
		const float DesiredBlendInTime = LayerData.BlendInTime.GetValue(InstanceData->OwningAssetInstance);
		if (DesiredBlendInTime != InstanceData->LayerBlendInTime)
		{
			InstanceData->LayerBlendInTime = DesiredBlendInTime;
			
			// If we are currently blending in, we have to update the blend time
			if (!InstanceData->AlphaBlend.IsComplete() && InstanceData->AlphaBlend.GetDesiredValue() > 0.0f)
			{
				InstanceData->AlphaBlend.SetBlendTime(InstanceData->LayerBlendInTime);
			}
		}

		// Update Layer Blend Out Time
		const float DesiredBlendOutTime = LayerData.BlendOutTime.GetValue(InstanceData->OwningAssetInstance);
		if (DesiredBlendOutTime != InstanceData->LayerBlendOutTime)
		{
			InstanceData->LayerBlendOutTime = DesiredBlendOutTime;
			if (!InstanceData->AlphaBlend.IsComplete() && InstanceData->AlphaBlend.GetDesiredValue() <= 0.0f)
			{
				InstanceData->AlphaBlend.SetBlendTime(InstanceData->LayerBlendOutTime);
			}
		}
	}
	
	void FLayerDataProviderTrait::HandleLayerActivation(FInstanceData* InstanceData, const FUAFLayerProperties& LayerData) const
	{
		if (InstanceData == nullptr)
		{
			UE_LOGF(LogAnimation, Error, "Layer enabled status could not be resolved - Instance Data was null.");
			return;
		}
		
		const bool bDesiredLayerActivation = LayerData.LayerEnabled.GetValue(InstanceData->OwningAssetInstance);
		if (bDesiredLayerActivation != InstanceData->bLayerEnabled)
		{
			InstanceData->bLayerEnabled = bDesiredLayerActivation;
			
			// If the layer is now enabled, we are blending in. 
			InstanceData->AlphaBlend.SetBlendTime(bDesiredLayerActivation ? InstanceData->LayerBlendInTime : InstanceData->LayerBlendOutTime); 
			InstanceData->AlphaBlend.SetValueRange(InstanceData->EffectiveLayerWeight, bDesiredLayerActivation ? InstanceData->TargetLayerWeight : 0.0f);
		}
	}

	float FLayerDataProviderTrait::GetBlendWeight(const FExecutionContext& Context, const TTraitBinding<IContinuousBlend>& Binding, int32 ChildIndex) const
	{		
		const FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		if (ChildIndex == 0)
		{
			return 1.0f - InstanceData->EffectiveLayerWeight;
		}
		
		if (ChildIndex == 1)
		{
			return InstanceData->EffectiveLayerWeight;
		}
		
		UAF_TRAIT_LOG(Warning, TEXT("Requested blend weight for invalid child index %d."), ChildIndex);
		return -1.0f; // Invalid Child Index 
	}

	const UUAFBlendMask* FLayerDataProviderTrait::GetBlendMask(const FExecutionContext& Context, const TTraitBinding<IContinuousBlend>& Binding, int32 ChildIndex) const
	{
		const FSharedData* SharedData = Binding.GetSharedData<FSharedData>();
		const FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		
		return SharedData->LayerProperties.BlendMask.GetValue<UUAFBlendMask>(InstanceData->OwningAssetInstance);
	}
	
	uint32 FLayerDataProviderTrait::GetNumChildren(const FExecutionContext& Context, const TTraitBinding<IHierarchy>& Binding) const
	{
		const FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		return InstanceData->CacheOnlyInput.IsValid() ? 1 : 0;
	}
	
	void FLayerDataProviderTrait::GetChildren(const FExecutionContext& Context, const TTraitBinding<IHierarchy>& Binding, FChildrenArray& Children) const
	{
		// Only do this if cache only mode 
		const FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		if (InstanceData->CacheOnlyInput.IsValid())
		{
			Children.Add(InstanceData->CacheOnlyInput);
		}
	}
	
#if UAF_TRACE_ENABLED
	void FLayerDataProviderTrait::TraceLayer(FExecutionContext& Context, const TTraitBinding<IUpdate>& Binding) const
	{

		const FSharedData* SharedData = Binding.GetSharedData<FSharedData>();
		const FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		
		FAnimNextGraphInstance* OwningAssetInstance = &Binding.GetTraitPtr().GetNodeInstance()->GetOwner();
		Layering::FLayerStateEntry NewLayerStateEntry;
		NewLayerStateEntry.EffectiveWeight = InstanceData->EffectiveLayerWeight;
		NewLayerStateEntry.DesiredWeight = InstanceData->TargetLayerWeight;
		NewLayerStateEntry.LayerName = SharedData->LayerName;
		NewLayerStateEntry.BlendInTime = InstanceData->LayerBlendInTime;
		NewLayerStateEntry.BlendOutTime = InstanceData->LayerBlendOutTime;
		NewLayerStateEntry.LayerIndex = SharedData->LayerIndex;
		NewLayerStateEntry.bEnabled = InstanceData->bLayerEnabled;
		NewLayerStateEntry.BlendAlpha = InstanceData->AlphaBlend.GetAlpha();
		NewLayerStateEntry.BlendTimeRemaining = InstanceData->AlphaBlend.GetBlendTimeRemaining();
		NewLayerStateEntry.BlendOption = static_cast<uint8>(InstanceData->AlphaBlend.GetBlendOption());
		NewLayerStateEntry.LayerStackAssetPath = SharedData->LayerStackPath;
		
		if (const UCurveFloat* CustomCurve = InstanceData->AlphaBlend.GetCustomCurve())
		{
			NewLayerStateEntry.CustomCurvePath = CustomCurve->GetPathName();
		}
		else
		{
			NewLayerStateEntry.CustomCurvePath = FString();
		}
		
		if (const UUAFBlendMask* BlendMask = SharedData->LayerProperties.BlendMask.GetValue<UUAFBlendMask>(OwningAssetInstance))
		{
			NewLayerStateEntry.BlendMaskPath = BlendMask->GetPathName();
		}
		else
		{
			NewLayerStateEntry.BlendMaskPath = FString();
		}

		TRACE_UAF_LAYER(OwningAssetInstance->GetUniqueId(), NewLayerStateEntry, Context.GetHostObject());
	}
#endif
}
