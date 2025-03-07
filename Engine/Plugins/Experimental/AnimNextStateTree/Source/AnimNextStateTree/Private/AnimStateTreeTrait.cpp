// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimStateTreeTrait.h"

#include "AnimNextStateTreeContext.h"
#include "AnimNextStateTreeSchema.h"
#include "StateTreeExecutionContext.h"
#include "Graph/AnimNextGraphInstance.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "TraitCore/NodeInstance.h"

#if ENABLE_ANIM_DEBUG 
#include "Debugger/StateTreeRuntimeValidation.h"
#endif // ENABLE_ANIM_DEBUG 

namespace UE::AnimNext
{
	AUTO_REGISTER_ANIM_TRAIT(FStateTreeTrait)

	// Trait implementation boilerplate
	#define TRAIT_INTERFACE_ENUMERATOR(GeneratorMacro) \
	GeneratorMacro(IUpdate) \
	GeneratorMacro(IGarbageCollection) \

	GENERATE_ANIM_TRAIT_IMPLEMENTATION(FStateTreeTrait, TRAIT_INTERFACE_ENUMERATOR, NULL_ANIM_TRAIT_INTERFACE_ENUMERATOR, NULL_ANIM_TRAIT_EVENT_ENUMERATOR)
	#undef TRAIT_INTERFACE_ENUMERATOR


	void FStateTreeTrait::FInstanceData::Construct(const FExecutionContext& Context, const FTraitBinding& Binding)
	{
		FTrait::FInstanceData::Construct(Context, Binding);
		IGarbageCollection::RegisterWithGC(Context, Binding);
	}

	void FStateTreeTrait::FInstanceData::Destruct(const FExecutionContext& Context, const FTraitBinding& Binding)
	{
		// @TODO: UE-240683
		// We should call stop, but at the moment we don't have a good time / way to do that 
		
//		// Use Transient as owner, since our owning component is already dis-associated by now and all we need is the ST + Instance to stop.
//		UObject* Owner = GetTransientPackage();
//
//		if (StateTree && false)
//		{
//			FStateTreeExecutionContext StateTreeExecutionContext(*Owner, *StateTree, InstanceData);
//#if ENABLE_ANIM_DEBUG 
//			// Clear owner, since at this point we are destructing and don't care about the context.
//			// Also since the real owner may be GC'd by now (shutdown, level swap, etc).
//			InstanceData.GetRuntimeValidation().SetContext(nullptr, StateTree);
//#endif // ENABLE_ANIM_DEBUG 
//			FAnimNextStateTreeTraitContext TraitContext(const_cast<FExecutionContext&>(Context), &Binding);
//
//			// @TODO: In separate CL make a helper method to do this. 
//			StateTreeExecutionContext.SetCollectExternalDataCallback(FOnCollectStateTreeExternalData::CreateLambda([this, &TraitContext]( const FStateTreeExecutionContext& Context, const UStateTree* StateTree, TArrayView<const FStateTreeExternalDataDesc> ExternalDataDescs, TArrayView<FStateTreeDataView> OutDataViews) -> bool
//			{
//				for (int32 Index = 0; Index < ExternalDataDescs.Num(); Index++)
//				{
//					const FStateTreeExternalDataDesc& ItemDesc = ExternalDataDescs[Index];
//					if (ItemDesc.Struct != nullptr)
//					{
//						if (ItemDesc.Struct->IsChildOf(FAnimNextStateTreeTraitContext::StaticStruct()))
//						{
//							OutDataViews[Index] = FStateTreeDataView(FAnimNextStateTreeTraitContext::StaticStruct(), reinterpret_cast<uint8*>(&TraitContext));
//						}
//					}
//				}
//
//				return true;
//			}));
//
//			StateTreeExecutionContext.Stop();
//		}

		FTrait::FInstanceData::Destruct(Context, Binding);
		IGarbageCollection::UnregisterWithGC(Context, Binding);
	}

	void FStateTreeTrait::OnBecomeRelevant(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const
	{
		const FSharedData* SharedData = Binding.GetSharedData<FSharedData>();
		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		InstanceData->StateTree = SharedData->StateTreeReference.GetStateTree();

		if (InstanceData->StateTree)
		{
			UObject* Owner = GetTransientPackage();
#if ENABLE_ANIM_DEBUG 
			Owner = const_cast<UObject*>(Context.GetHostObject());
			// @TODO: Makes unique, but breaks visual logger
			Owner = Owner ? Owner->GetOuter() : Owner;

			if (!Owner)
			{
				return;
			}
#endif // ENABLE_ANIM_DEBUG 

			FStateTreeExecutionContext StateTreeExecutionContext(*Owner, *InstanceData->StateTree, InstanceData->InstanceData);

			FAnimNextStateTreeTraitContext TraitContext(Context, &Binding);
			StateTreeExecutionContext.SetContextDataByName(UStateTreeAnimNextSchema::AnimStateTreeExecutionContextName, FStateTreeDataView(FAnimNextStateTreeTraitContext::StaticStruct(), reinterpret_cast<uint8*>(&TraitContext)));

			FAnimNextGraphInstance* OwnerGraphInstance = &Binding.GetTraitPtr().GetNodeInstance()->GetOwner();
			bool bPropertyLayoutMatches = FStructUtils::TheSameLayout(InstanceData->StateTree->GetDefaultParameters().GetPropertyBagStruct(), OwnerGraphInstance->GetVariables().GetPropertyBagStruct());

			if(OwnerGraphInstance && ensure(bPropertyLayoutMatches))
			{
				const FInstancedPropertyBag& StateTreeParameters = InstanceData->StateTree->GetDefaultParameters();
				FStructView MutableVariables = OwnerGraphInstance->GetMutableVariables().GetMutableValue();
				
				const FRigVMExtendedExecuteContext& ExtendedExecuteContext = OwnerGraphInstance->GetExtendedExecuteContext();

				// This copy-behaviour is temporary until we find a better way to directly patch the StateTree property binding/copies
				const int32 NumVariables = StateTreeParameters.GetNumPropertiesInBag();
				for(int32 VariableIndex = 0; VariableIndex < NumVariables; ++VariableIndex)
				{
					if (ExtendedExecuteContext.ExternalVariableRuntimeData.IsValidIndex(VariableIndex) && MutableVariables.GetMemory())
					{
						const FPropertyBagPropertyDesc& Desc = StateTreeParameters.GetPropertyBagStruct()->GetPropertyDescs()[VariableIndex];
						void* TargetAddress = Desc.CachedProperty->ContainerPtrToValuePtr<void*>(MutableVariables.GetMemory());
						void const* SourceAddress = ExtendedExecuteContext.ExternalVariableRuntimeData[VariableIndex].Memory;

						Desc.CachedProperty->CopyCompleteValue(TargetAddress, SourceAddress);
					}
				}
				
				StateTreeExecutionContext.SetCollectExternalDataCallback(FOnCollectStateTreeExternalData::CreateLambda([this, &TraitContext]( const FStateTreeExecutionContext& Context, const UStateTree* StateTree, TArrayView<const FStateTreeExternalDataDesc> ExternalDataDescs, TArrayView<FStateTreeDataView> OutDataViews) -> bool
				{
					for (int32 Index = 0; Index < ExternalDataDescs.Num(); Index++)
					{
						const FStateTreeExternalDataDesc& ItemDesc = ExternalDataDescs[Index];
						if (ItemDesc.Struct != nullptr)
						{
							if (ItemDesc.Struct->IsChildOf(FAnimNextStateTreeTraitContext::StaticStruct()))
							{
								OutDataViews[Index] = FStateTreeDataView(FAnimNextStateTreeTraitContext::StaticStruct(), reinterpret_cast<uint8*>(&TraitContext));
							}
						}
					}

					return true;
				}));
		
				if (StateTreeExecutionContext.IsValid())
				{
					StateTreeExecutionContext.Start(&OwnerGraphInstance->GetVariables());
				}
			}
			else
			{
				if (StateTreeExecutionContext.IsValid())
				{
					UE_LOG(LogAnimation, Error, TEXT("Failed to start StateTree. PropertyLayoutMatch: %u"), bPropertyLayoutMatches);
					StateTreeExecutionContext.Stop(EStateTreeRunStatus::Failed);
				}
			}
			
		}	
	}

	void FStateTreeTrait::PreUpdate(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const
	{
		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		if (InstanceData->StateTree)
		{
			UObject* Owner = GetTransientPackage();
#if ENABLE_ANIM_DEBUG 
			Owner = const_cast<UObject*>(Context.GetHostObject());
			// @TODO: Makes unique, but breaks visual logger
			Owner = Owner ? Owner->GetOuter() : Owner;

			if (!Owner)
			{
				return;
			}
#endif // ENABLE_ANIM_DEBUG 
			
			FStateTreeExecutionContext StateTreeExecutionContext(*Owner, *InstanceData->StateTree, InstanceData->InstanceData);
			FAnimNextGraphInstance* OwnerGraphInstance = &Binding.GetTraitPtr().GetNodeInstance()->GetOwner();
			if(OwnerGraphInstance && StateTreeExecutionContext.GetLastTickStatus() != EStateTreeRunStatus::Failed)
			{
				FAnimNextStateTreeTraitContext TraitContext(Context, &Binding);
				StateTreeExecutionContext.SetContextDataByName(UStateTreeAnimNextSchema::AnimStateTreeExecutionContextName, FStateTreeDataView(FAnimNextStateTreeTraitContext::StaticStruct(), reinterpret_cast<uint8*>(&TraitContext)));

				const FInstancedPropertyBag& StateTreeParameters = InstanceData->StateTree->GetDefaultParameters();
				FStructView MutableVariables = InstanceData->InstanceData.GetMutableStorage().GetMutableGlobalParameters();
				
				const FRigVMExtendedExecuteContext& ExtendedExecuteContext = OwnerGraphInstance->GetExtendedExecuteContext();

				// This copy-behaviour is temporary until we find a better way to directly patch the StateTree property binding/copies
				const int32 NumVariables = StateTreeParameters.GetNumPropertiesInBag();
				for(int32 VariableIndex = 0; VariableIndex < NumVariables; ++VariableIndex)
				{
					if (ExtendedExecuteContext.ExternalVariableRuntimeData.IsValidIndex(VariableIndex) && MutableVariables.GetMemory())
					{
						const FPropertyBagPropertyDesc& Desc = StateTreeParameters.GetPropertyBagStruct()->GetPropertyDescs()[VariableIndex];
						void* TargetAddress = Desc.CachedProperty->ContainerPtrToValuePtr<void*>(MutableVariables.GetMemory());
						void const* SourceAddress = ExtendedExecuteContext.ExternalVariableRuntimeData[VariableIndex].Memory;
						Desc.CachedProperty->CopyCompleteValue(TargetAddress, SourceAddress);
					}
				}

				StateTreeExecutionContext.SetCollectExternalDataCallback(FOnCollectStateTreeExternalData::CreateLambda([this, &TraitContext]( const FStateTreeExecutionContext& Context, const UStateTree* StateTree, TArrayView<const FStateTreeExternalDataDesc> ExternalDataDescs, TArrayView<FStateTreeDataView> OutDataViews) -> bool
				{
					for (int32 Index = 0; Index < ExternalDataDescs.Num(); Index++)
					{
						const FStateTreeExternalDataDesc& ItemDesc = ExternalDataDescs[Index];
						if (ItemDesc.Struct != nullptr)
						{
							if (ItemDesc.Struct->IsChildOf(FAnimNextStateTreeTraitContext::StaticStruct()))
							{
								OutDataViews[Index] = FStateTreeDataView(FAnimNextStateTreeTraitContext::StaticStruct(), reinterpret_cast<uint8*>(&TraitContext));
							}
						}
					}

					return true;
				}));

				StateTreeExecutionContext.Tick(TraitState.GetDeltaTime());
			}
		}
	}

	void FStateTreeTrait::AddReferencedObjects(const FExecutionContext& Context, const TTraitBinding<IGarbageCollection>& Binding, FReferenceCollector& Collector) const
	{
		IGarbageCollection::AddReferencedObjects(Context, Binding, Collector);

		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		Collector.AddReferencedObject(InstanceData->StateTree);
	}
}
