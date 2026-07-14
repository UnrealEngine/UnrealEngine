// Copyright Epic Games, Inc. All Rights Reserved.

#include "ControlRigTrait.h"
#include "EntityEasingModifier.h"
#include "EntitySkeletalAnimation.h"
#include "EntityWorldTransformModuleComponent.h"
#include "Module/UAFMeshTransformComponent.h"
#include "Easing/EntitySkeletonEasingModifierImpl.h"
#include "ModifierStack/EntitySkeletonModifierStackImpl.h"
#include "MeshEntityComponent.h"
#include "Modules/ModuleManager.h"
#include "Components/ComponentInterfaces.h"
#include "MeshEntityComponentImpl_Skinned.h"
#include "AnimSequence/EntityAnimationSequenceImpl.h"
#include "ControlRig/EntityControlRigImpl.h"
#include "Assets/AssetTypes.h"
#include "Injection/InjectionSiteTrait.h"
#include "Engine/SkeletalMesh.h"
#include "Factory/AnimGraphFactory.h"
#include "Factory/SystemFactory.h"
#include "Graph/UAFSystemOutputComponent.h"
#include "Easing/EasingModifierTrait.h"
#include "Easing/UAFEntitySkeletonEasingModifierInput.h"
#include "Easing/UAFGraphFactoryAsset_EntitySkeletonEasingModifier.h"
#include "ModifierStack/LayerStackTrait.h"
#include "Module/AnimNextModuleInstance.h"
#include "Native/UAFSimplePrePhysicsGraphComponent.h"
#include "Traits/InputValueTrait.h"
#include "Traits/SequencePlayerTraitData.h"
#include "UAF/UAFAssetFactory.h"
#include "UObject/Class.h"
#include "ControlRigBlueprintGeneratedClass.h"
#include "AnimSequence/TimeControlTrait.h"

class FEntitySkeletalAnimationModule : public IModuleInterface
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override
	{
		// Cache the UClass now: at shutdown the Verse script binding is gone, so calling StaticClass() there
		// would trip the "Missing script class binding for mesh_component" ensure.
		MeshComponentClass = verse::mesh_component::StaticClass();
		ISkinnedMeshComponent::AddImplementer({MeshComponentClass, [](UObject* Obj) -> TArray<ISkinnedMeshComponent*>
		{
			verse::mesh_component* component = Cast<verse::mesh_component>(Obj);
			if (ISkinnedMeshComponent* Interface = component ? component->GetSkinnedMeshComponentInterface() : nullptr)
			{
				return { Interface };
			}
			return {};
		}});
		verse::mesh_component::RegisterDefaultImplementation("SkeletalMesh",
			[](verse::mesh_component& Owner) -> TUniquePtr<FMeshEntityComponentBaseImpl>
			{
				return MakeUnique<FMeshEntityComponentImpl_Skinned>(Owner);
			});

		FDelayedAutoRegisterHelper(EDelayedRegisterRunPhase::EndOfEngineInit, []()
		{
			// Register skeletal_animation implementations
			verse::skeletal_animation::RegisterTypes();
		});

		// Register system factories
		// modifier_stack(skeleton)
		{
			FUAFSystemFactoryParams Params;
			Params.AddComponent<FUAFSimplePrePhysicsGraphComponent>();
			Params.AddComponent<FUAFSystemOutputComponent>();
			Params.AddComponent<FEntityWorldTransformModuleComponent>();
			Params.AddComponent<FUAFMeshTransformComponent>();
			Params.AddPublicVariablesStruct<UE::UAF::FInjectionSiteTraitData>();
			Params.AddInitializeTask([](const UE::UAF::FInstanceTaskContext& InContext)
			{
				FUAFAssetInstance& AssetInstance = InContext.GetAssetInstance();
#if UE_TRACE_ENABLED
				AssetInstance.SetDebugName(TEXT("modifier_stack(skeleton)"));
#endif
				FAnimNextModuleInstance* ModuleInstance = AssetInstance.GetRootInstance();
				check(ModuleInstance);
				verse::modifier_stack* Stack = CastChecked<verse::modifier_stack>(ModuleInstance->GetObject());

				ensure(InContext.AccessVariablesStruct<UE::UAF::FInjectionSiteTraitData>([Stack](UE::UAF::FInjectionSiteTraitData& InStruct)
				{
					InStruct.Graph.Asset = Stack;
				}));

				UEntitySkeletonModifierStackImpl* StackImpl = Stack->GetImplChecked<UEntitySkeletonModifierStackImpl>();

				FUAFSystemOutputComponent* OutputPoseComponent = AssetInstance.TryGetComponent<FUAFSystemOutputComponent>();
				if (ensure(OutputPoseComponent))
				{
					OutputPoseComponent->BindSystemOutputAdapter(*StackImpl->MeshImpl);
				};

				FEntityWorldTransformModuleComponent* TransformComponent = AssetInstance.TryGetComponent<FEntityWorldTransformModuleComponent>();
				if (ensure(TransformComponent))
				{
					TransformComponent->SetMeshImpl(StackImpl->MeshImpl);
				}
			});
			UE::UAF::FSystemFactory::RegisterAsset<FUAFGraphFactoryAsset_EntitySkeletonModifierStack>(MoveTemp(Params));
		}

		// Register graph factories
		// modifier_stack(skeleton)
		{
			EntitySkeletonModifierStackImplClassName = UE::UAF::FAssetDataFactory::RegisterAsset<FUAFGraphFactoryAsset_EntitySkeletonModifierStack, verse::modifier_stack>([](const verse::modifier_stack* InStack)
			{
				check(InStack);
				return FUAFGraphFactoryAsset_EntitySkeletonModifierStack(InStack);
			});

			FAnimNextFactoryParams Params;
			Params.AddTraitStruct<FUAFLayerStackSharedData>(UE::UAF::ETraitVariableMapping::None, 0);
#if UE_TRACE_ENABLED
			Params.AddInitializeTask([](const UE::UAF::FInstanceTaskContext& InContext)
			{
				InContext.GetAssetInstance().SetDebugName(TEXT("modifier_stack(skeleton)"));
			});
#endif
			UE::UAF::FAnimGraphFactory::RegisterAsset<FUAFGraphFactoryAsset_EntitySkeletonModifierStack>(MoveTemp(Params));
		}

		// skeletal_animation
		{
			EntitySkeletonAnimationBaseImplClassName = UE::UAF::FAssetDataFactory::RegisterAsset<FUAFGraphFactoryAsset_EntitySkeletalAnimationBase, verse::skeletal_animation >(
				[](const verse::skeletal_animation* SkeletalAnimation) -> TInstancedStruct<FUAFGraphFactoryAsset_EntitySkeletalAnimationBase>
				{
						TInstancedStruct<FUAFGraphFactoryAsset_EntitySkeletalAnimationBase> Result;

						TNonNullPtr<verse::asset> Asset = SkeletalAnimation->GetAsset();
									
						if (Asset->IsA<verse::animation_sequence>())
						{
							Result.InitializeAs<FUAFGraphFactoryAsset_EntityAnimSequence>(const_cast<verse::skeletal_animation*>(SkeletalAnimation));
						}
						else if (Asset->IsA<verse::control_rig>() || Asset->IsA<verse::control_rig_blueprint>())
						{
							Result.InitializeAs<FUAFGraphFactoryAsset_EntityControlRig>(const_cast<verse::skeletal_animation*>(SkeletalAnimation));
						}
						else
						{
							check(false);
						}

						return Result;
				});
		}

		// FUAFGraphFactoryAsset_EntityAnimationSequence
		{
			FAnimNextFactoryParams Params;
			Params.AddTraitStruct<UE::UAF::FSequencePlayerData>(UE::UAF::ETraitVariableMapping::All, 0);
			Params.AddTraitStruct<FTimeControlTraitSharedData>(UE::UAF::ETraitVariableMapping::All, 0);
#if UE_TRACE_ENABLED
			Params.AddInitializeTask([](const UE::UAF::FInstanceTaskContext& InContext)
			{
				ensure(InContext.AccessVariablesStruct<UE::UAF::FSequencePlayerData>([&InContext](UE::UAF::FSequencePlayerData& InSequencePlayerData)
				{
					FUAFAssetInstance& AssetInstance = InContext.GetAssetInstance();
					AssetInstance.SetDebugName(InSequencePlayerData.AnimSequence ? InSequencePlayerData.AnimSequence->GetFName() : TEXT("skeletal_animation"));
				}));
			});
#endif

			UE::UAF::FAnimGraphFactory::RegisterAsset<FUAFGraphFactoryAsset_EntityAnimSequence>(
				MoveTemp(Params),
				[](const FUAFGraphFactoryAsset_EntityAnimSequence& AssetData, FAnimNextFactoryParams& InOutFactoryParams)
				{
					ensure(InOutFactoryParams.AccessTraitStruct<UE::UAF::FSequencePlayerData>(0, [&AssetData](UE::UAF::FSequencePlayerData& InSequencePlayerData)
					{
						const verse::skeletal_animation* SkeletalAnimation = AssetData.GetSkeletalAnimation();
						TValueOrError<UObject*, verse::skeletal_animation::EAssetError> AssetOrError = SkeletalAnimation->GetUEAsset();
						UObject* Object = AssetOrError.HasValue() ? AssetOrError.GetValue() : nullptr;

						// NullAllowed here because the asset may not yet be async loaded
						InSequencePlayerData.AnimSequence = CastChecked<UAnimSequence>(Object, ECastCheckedType::NullAllowed);
						InSequencePlayerData.PlayRate = 1.0f;
						InSequencePlayerData.StartPosition = 0.0f;
						InSequencePlayerData.LoopMode = UE::UAF::EAnimAssetLoopMode::Auto;
					}));

					ensure(InOutFactoryParams.AccessTraitStruct<FTimeControlTraitSharedData>(0, [&AssetData](FTimeControlTraitSharedData& InTimeControlData)
					{
						const verse::skeletal_animation* SkeletalAnimation = AssetData.GetSkeletalAnimation();
						InTimeControlData.bPlaying = (bool)SkeletalAnimation->bPlaying;
					}));
				});
		}

		// FUAFGraphFactoryAsset_EntityControlRig
		{
			FAnimNextFactoryParams Params;
			Params.AddVariableStruct<FUAFLayerIncomingValue>();
			Params.AddTraitStruct<FControlRigTraitSharedData_v2>(UE::UAF::ETraitVariableMapping::None, 0);
			Params.AddTraitStruct<FUAFInputValueTraitSharedData>(UE::UAF::ETraitVariableMapping::None, 1);
			Params.AddLink(1, 0, 0, GET_MEMBER_NAME_CHECKED(FControlRigTraitSharedData_v2, Input));
#if UE_TRACE_ENABLED
			Params.AddInitializeTask([](const UE::UAF::FInstanceTaskContext& InContext)
				{
					InContext.GetAssetInstance().SetDebugName(TEXT("skeletal_animation(control_rig)"));
				});
#endif
			UE::UAF::FAnimGraphFactory::RegisterAsset<FUAFGraphFactoryAsset_EntityControlRig>(
				MoveTemp(Params),
				[](const FUAFGraphFactoryAsset_EntityControlRig& AssetData, FAnimNextFactoryParams& InOutFactoryParams)
				{
					ensure(InOutFactoryParams.AccessTraitStruct<FControlRigTraitSharedData_v2>(0, [&AssetData, &InOutFactoryParams](FControlRigTraitSharedData_v2& InControlRigData)
						{
							const verse::skeletal_animation* SkeletalAnimation = AssetData.GetSkeletalAnimation();
							TValueOrError<UObject*, verse::skeletal_animation::EAssetError> AssetOrError = SkeletalAnimation->GetUEAsset();
							UObject* Object = AssetOrError.HasValue() ? AssetOrError.GetValue() : nullptr;

							if (UControlRigBlueprintGeneratedClass* ControlRigClass = Cast<UControlRigBlueprintGeneratedClass>(Object))
							{
								InControlRigData.ControlRigAssetReference.Set(ControlRigClass);
							}
							else if (UControlRigRuntimeAsset* ControlRigRuntimeAsset = Cast<UControlRigRuntimeAsset>(Object))
							{
								InControlRigData.ControlRigAssetReference.Set(ControlRigRuntimeAsset);
							}

							if (InControlRigData.ControlRigAssetReference.IsValid())
							{
								InOutFactoryParams.AddPublicVariablesRigVMAsset(InControlRigData.ControlRigAssetReference.Get());
							}
						}));

					ensure(InOutFactoryParams.AccessTraitStruct<FUAFInputValueTraitSharedData>(1, [&AssetData](FUAFInputValueTraitSharedData& InInputTrait)
						{
							InInputTrait.Input = FAnimNextVariableReference::FromName(GET_MEMBER_NAME_CHECKED(FUAFLayerIncomingValue, Input), FUAFLayerIncomingValue::StaticStruct());
						}));
				});
		}

		// easing_modifier(skeleton)
		{
			EntityEasingModifierClassName = UE::UAF::FAssetDataFactory::RegisterAsset<FUAFGraphFactoryAsset_EntitySkeletonEasingModifier, verse::easing_modifier>([](const verse::easing_modifier* InEasingModifier)
			{
				return FUAFGraphFactoryAsset_EntitySkeletonEasingModifier(const_cast<verse::easing_modifier*>(InEasingModifier));
			});
			
			FAnimNextFactoryParams Params;
			Params.AddVariableStruct<FUAFLayerIncomingValue>();
			Params.AddVariableStruct<FUAFEntitySkeletonEasingModifierInput>();
			Params.AddTraitStruct<FEasingModifierTraitSharedData>(UE::UAF::ETraitVariableMapping::None, 0);
			Params.AddTraitStruct<FUAFInputValueTraitSharedData>(UE::UAF::ETraitVariableMapping::None, 1);
			Params.AddTraitStruct<FUAFInputValueTraitSharedData>(UE::UAF::ETraitVariableMapping::None, 2);
			Params.AddLink(1, 0, 0, GET_MEMBER_NAME_CHECKED(FEasingModifierTraitSharedData, Source));
			Params.AddLink(2, 0, 0, GET_MEMBER_NAME_CHECKED(FEasingModifierTraitSharedData, Target));
			static const FAnimNextVariableReference TargetInputWeightVariable = FAnimNextVariableReference::FromName(GET_MEMBER_NAME_CHECKED(FUAFEntitySkeletonEasingModifierInput, TargetInputWeight), FUAFEntitySkeletonEasingModifierInput::StaticStruct());
			Params.AddVariableMapping(TargetInputWeightVariable, 0, 0, GET_MEMBER_NAME_CHECKED(FEasingModifierTraitSharedData, BlendWeight));
			static const FAnimNextVariableReference BlendAVariable = FAnimNextVariableReference::FromName(GET_MEMBER_NAME_CHECKED(FUAFEntitySkeletonEasingModifierInput, Source), FUAFEntitySkeletonEasingModifierInput::StaticStruct());
			Params.AddVariableMapping(BlendAVariable, 1, 0, GET_MEMBER_NAME_CHECKED(FUAFInputValueTraitSharedData, Input));
			static const FAnimNextVariableReference BlendBVariable = FAnimNextVariableReference::FromName(GET_MEMBER_NAME_CHECKED(FUAFEntitySkeletonEasingModifierInput, Target), FUAFEntitySkeletonEasingModifierInput::StaticStruct());
			Params.AddVariableMapping(BlendBVariable, 2, 0, GET_MEMBER_NAME_CHECKED(FUAFInputValueTraitSharedData, Input));


			Params.AddInitializeTask([](const UE::UAF::FInstanceTaskContext& InContext)
			{
#if UE_TRACE_ENABLED
				InContext.GetAssetInstance().SetDebugName(TEXT("easing_modifier(skeleton)"));
#endif
				ensure(InContext.AccessVariablesStruct<FUAFEntitySkeletonEasingModifierInput>([](FUAFEntitySkeletonEasingModifierInput& InEasingModifierInput)
				{
					InEasingModifierInput.Source = FAnimNextVariableReference::FromName(GET_MEMBER_NAME_CHECKED(FUAFLayerIncomingValue, Input), FUAFLayerIncomingValue::StaticStruct());
					InEasingModifierInput.Target = FAnimNextVariableReference::FromName(GET_MEMBER_NAME_CHECKED(FUAFEntitySkeletonEasingModifierInput, TargetInputPose), FUAFEntitySkeletonEasingModifierInput::StaticStruct());
				}));
			});

			UE::UAF::FAnimGraphFactory::RegisterAsset<FUAFGraphFactoryAsset_EntitySkeletonEasingModifier>(MoveTemp(Params));
		}
	}

	virtual void ShutdownModule() override
	{
		// Use the cached UClass (don't call mesh_component::StaticClass() during shutdown — see StartupModule).
		ISkinnedMeshComponent::RemoveImplementer(MeshComponentClass);
		verse::mesh_component::UnregisterDefaultImplementation("SkeletalMesh");

		// Unregister skeletal_animation implementations
		verse::skeletal_animation::UnregisterTypes();

		UE::UAF::FAssetDataFactory::UnregisterAsset(EntitySkeletonModifierStackImplClassName);
		UE::UAF::FAssetDataFactory::UnregisterAsset(EntitySkeletonAnimationBaseImplClassName);
		UE::UAF::FAssetDataFactory::UnregisterAsset(EntityEasingModifierClassName);
	}

	FTopLevelAssetPath EntitySkeletonModifierStackImplClassName;
	FTopLevelAssetPath EntitySkeletonAnimationBaseImplClassName;
	FTopLevelAssetPath EntityEasingModifierClassName;

	// Cached verse::mesh_component UClass, captured at StartupModule so ShutdownModule never has to call
	// StaticClass() once the Verse script bindings are gone.
	UClass* MeshComponentClass = nullptr;
};

IMPLEMENT_MODULE(FEntitySkeletalAnimationModule, EntitySkeletalAnimation);
