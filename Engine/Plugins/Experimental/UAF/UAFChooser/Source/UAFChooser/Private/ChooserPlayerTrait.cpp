// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChooserPlayerTrait.h"

#include "Factory/AnimGraphFactory.h"
#include "TraitCore/NodeInstance.h"
#include "TraitInterfaces/IGraphFactory.h"
#include "TraitInterfaces/ITimeline.h"
#include "Module/AnimNextModuleInstance.h"
#include "TraitInterfaces/IHierarchy.h"

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// FChooserPlayerTrait

namespace UE::UAF
{
	AUTO_REGISTER_ANIM_TRAIT(FChooserPlayerTrait)

	#define TRAIT_INTERFACE_ENUMERATOR(GeneratorMacro) \
		GeneratorMacro(IUpdate) \

	// Trait required interfaces implementation boilerplate
    #define TRAIT_REQUIRED_INTERFACE_ENUMERATOR(GeneratorMacroRequired) \
    	GeneratorMacroRequired(IBlendStack) \

	// Trait implementation boilerplate
	GENERATE_ANIM_TRAIT_IMPLEMENTATION(FChooserPlayerTrait, TRAIT_INTERFACE_ENUMERATOR, TRAIT_REQUIRED_INTERFACE_ENUMERATOR, NULL_ANIM_TRAIT_EVENT_ENUMERATOR)
	#undef TRAIT_INTERFACE_ENUMERATOR
	
	void FChooserPlayerTrait::FInstanceData::Construct(const FExecutionContext& Context, const FTraitBinding& Binding)
	{
		FTrait::FInstanceData::Construct(Context, Binding);
	}

	void FChooserPlayerTrait::FInstanceData::Destruct(const FExecutionContext& Context, const FTraitBinding& Binding)
	{
		FTrait::FInstanceData::Destruct(Context, Binding);
	}

	void FChooserPlayerTrait::EvaluateChooser(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const
	{
		
		const FSharedData* SharedData = Binding.GetSharedData<FSharedData>();
        check(SharedData);
        
       	FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
       	check(InstanceData);
        	
		if (SharedData->Chooser)
		{
			FChooserEvaluationContext ChooserContext;
			ChooserContext.AddStructViewParam(FStructView::Make(Binding.GetTraitPtr().GetNodeInstance()->GetOwner()));

			FUAFChooserPlayerSettings Settings;
			ChooserContext.AddStructViewParam(FStructView::Make(Settings));

			// Add outer object, only for Debugging
			ChooserContext.AddObjectParam(const_cast<UObject*>(Context.GetHostObject()));

			UObject* Result = nullptr;
			UChooserTable::EvaluateChooser(ChooserContext, SharedData->Chooser, FObjectChooserBase::FObjectChooserIteratorCallback::CreateLambda([&Result](UObject* InResult)
			{
				if (InResult)
				{
					Result = InResult;
					return FObjectChooserBase::EIteratorStatus::Stop;
				}
				return FObjectChooserBase::EIteratorStatus::Continue;
			}));

			if (Result != InstanceData->CurrentSelection)
			{
				IBlendStack::FGraphRequest GraphRequest;

				if (Settings.FactoryParams)
				{
					GraphRequest.FactoryParams = *Settings.FactoryParams;
				}

				const UAnimNextAnimationGraph* AnimationGraph = IGraphFactory::GetOrBuildGraph(Context, Binding, Result,	GraphRequest.FactoryParams);
				
				if (AnimationGraph != nullptr)
				{
					TTraitBinding<IBlendStack> BlendStackTrait;
					Binding.GetStackInterface(BlendStackTrait);
					GraphRequest.FactoryObject = Result;
					GraphRequest.AnimationGraph = AnimationGraph;
					GraphRequest.BlendArgs.BlendTime = 0.2f;//todo

					BlendStackTrait.PushGraph(Context, MoveTemp(GraphRequest));
				}
				
				InstanceData->CurrentSelection = Result;
			}
		}
	}
	
	void FChooserPlayerTrait::OnBecomeRelevant(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const
	{
		IUpdate::OnBecomeRelevant(Context, Binding, TraitState);
		
		const FSharedData* SharedData = Binding.GetSharedData<FSharedData>();
        check(SharedData);
			
		if (SharedData->EvaluationFrequency == EChooserEvaluationFrequency::OnBecomeRelevant)
		{
			EvaluateChooser(Context, Binding, TraitState);
		}
	}
	
	void FChooserPlayerTrait::PreUpdate(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const
	{
		IUpdate::PreUpdate(Context, Binding, TraitState);
		const FSharedData* SharedData = Binding.GetSharedData<FSharedData>();
		check(SharedData);
        
		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		check(InstanceData);
	
		if (InstanceData->CurrentSelection == nullptr || SharedData->EvaluationFrequency == EChooserEvaluationFrequency::OnUpdate)
		{
			EvaluateChooser(Context, Binding, TraitState);
		}
		else if (SharedData->EvaluationFrequency == EChooserEvaluationFrequency::OnLoop)
		{
			TTraitBinding<IBlendStack> BlendStackTrait;
         	Binding.GetStackInterface(BlendStackTrait);

			FAnimNextGraphInstance* ChildInstance;
			BlendStackTrait.GetActiveGraphInstance(Context, ChildInstance);
			if (ChildInstance)
			{
				FTraitStackBinding ChildTraitStack;
				FWeakTraitPtr RootTrait = ChildInstance->GetGraphRootPtr();
				Context.GetStack(RootTrait, ChildTraitStack);

				TTraitBinding<ITimeline> Timeline;
				FTraitStackBinding StackBinding;
				if (IHierarchy::GetForwardedStackInterface<ITimeline>(Context, ChildTraitStack, StackBinding, Timeline))
				{
					FTimelineState ChildState;
					if (Timeline.GetState(Context, ChildState))
					{

						const float ChildTimeLeft = ChildState.GetTimeLeft();

						if (ChildTimeLeft > InstanceData->CachedTimeLeft)
						{
							EvaluateChooser(Context, Binding, TraitState);
						}

						InstanceData->CachedTimeLeft = ChildTimeLeft;
					}
				}
				
			}
		}
	}


} // namespace UE::UAF
