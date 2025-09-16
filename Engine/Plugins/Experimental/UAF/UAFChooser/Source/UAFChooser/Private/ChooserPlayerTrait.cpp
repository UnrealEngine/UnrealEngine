// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChooserPlayerTrait.h"

#include "Factory/AnimGraphFactory.h"
#include "TraitCore/NodeInstance.h"
#include "TraitInterfaces/IGraphFactory.h"
#include "Module/AnimNextModuleInstance.h"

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
	
	void FChooserPlayerTrait::OnBecomeRelevant(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const
	{
		IUpdate::OnBecomeRelevant(Context, Binding, TraitState);
	}
	
	void FChooserPlayerTrait::PreUpdate(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const
	{
		IUpdate::PreUpdate(Context, Binding, TraitState);

		const FSharedData* SharedData = Binding.GetSharedData<FSharedData>();
		check(SharedData);
		
		FInstanceData* InstanceData = Binding.GetInstanceData<FInstanceData>();
		check(InstanceData);
		
		if (SharedData->Chooser)
		{
			FChooserEvaluationContext ChooserContext;
			 // todo: this is wrong... I want to use the containing graph, but it fails to find module variables if I do
			const FAnimNextModuleInstance* Instance = Binding.GetTraitPtr().GetNodeInstance()->GetOwner().GetModuleInstance();
			ChooserContext.AddStructViewParam(FStructView::Make(*static_cast<FUAFAssetInstance*>(const_cast<FAnimNextModuleInstance*>(Instance))));
			// ChooserContext.AddStructViewParam(FStructView::Make(Binding.GetTraitPtr().GetNodeInstance()->GetOwner()));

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


} // namespace UE::UAF
