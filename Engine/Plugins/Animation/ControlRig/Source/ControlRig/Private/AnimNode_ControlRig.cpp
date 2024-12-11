// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNode_ControlRig.h"
#include "Animation/AnimTrace.h"
#include "ControlRig.h"
#include "ControlRigComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Animation/AnimInstanceProxy.h"
#include "GameFramework/Actor.h"
#include "Animation/NodeMappingContainer.h"
#include "AnimationRuntime.h"
#include "ControlRigObjectBinding.h"
#include "Algo/ForEach.h"
#include "Animation/AnimCurveUtils.h"
#include "Animation/AnimStats.h"
#include "Units/Execution/RigUnit_PrepareForExecution.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimNode_ControlRig)

#if WITH_EDITOR
#include "Editor.h"
#endif

FAnimNode_ControlRig::FAnimNode_ControlRig()
	: FAnimNode_ControlRigBase()
	, ControlRig(nullptr)
	, Alpha(1.f)
	, AlphaInputType(EAnimAlphaInputType::Float)
	, bAlphaBoolEnabled(true)
	, bSetRefPoseFromSkeleton(false)
	, AlphaCurveName(NAME_None)
	, LODThreshold(INDEX_NONE)
	, RefPoseSetterHash()
{
}

FAnimNode_ControlRig::~FAnimNode_ControlRig()
{
	if(ControlRig && ControlRig.IsResolved())
	{
		ControlRig->OnInitialized_AnyThread().RemoveAll(this);
	}
}

void FAnimNode_ControlRig::HandleOnInitialized_AnyThread(URigVMHost*, const FName&)
{
	RefPoseSetterHash.Reset();
}

void FAnimNode_ControlRig::OnInitializeAnimInstance(const FAnimInstanceProxy* InProxy, const UAnimInstance* InAnimInstance)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_FUNC()

	ControlRigPerClass.Reset();
	if(DefaultControlRigClass)
	{
		ControlRigClass = nullptr;
	}
	
	if(UpdateControlRigIfNeeded(InAnimInstance, InAnimInstance->GetRequiredBones()))
	{
		UpdateControlRigRefPoseIfNeeded(InProxy);
	}

	FAnimNode_ControlRigBase::OnInitializeAnimInstance(InProxy, InAnimInstance);

	InitializeProperties(InAnimInstance, GetTargetClass());
}

void FAnimNode_ControlRig::GatherDebugData(FNodeDebugData& DebugData)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_FUNC()

	FString DebugLine = DebugData.GetNodeName(this);
	DebugLine += FString::Printf(TEXT("(%s)"), *GetNameSafe(ControlRigClass.Get()));
	DebugData.AddDebugItem(DebugLine);
	Source.GatherDebugData(DebugData.BranchFlow(1.f));
}

void FAnimNode_ControlRig::Update_AnyThread(const FAnimationUpdateContext& Context)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_FUNC()
	QUICK_SCOPE_CYCLE_COUNTER(STAT_AnimNode_ControlRig_Update_AnyThread);

	if (IsLODEnabled(Context.AnimInstanceProxy))
	{
		GetEvaluateGraphExposedInputs().Execute(Context);

		// alpha handlers
		InternalBlendAlpha = 0.f;
		switch (AlphaInputType)
		{
		case EAnimAlphaInputType::Float:
			InternalBlendAlpha = AlphaScaleBias.ApplyTo(AlphaScaleBiasClamp.ApplyTo(Alpha, Context.GetDeltaTime()));
			break;
		case EAnimAlphaInputType::Bool:
			InternalBlendAlpha = AlphaBoolBlend.ApplyTo(bAlphaBoolEnabled, Context.GetDeltaTime());
			break;
		case EAnimAlphaInputType::Curve:
			if (UAnimInstance* AnimInstance = Cast<UAnimInstance>(Context.AnimInstanceProxy->GetAnimInstanceObject()))
			{
				InternalBlendAlpha = AlphaScaleBiasClamp.ApplyTo(AnimInstance->GetCurveValue(AlphaCurveName), Context.GetDeltaTime());
			}
			break;
		};

		// Make sure Alpha is clamped between 0 and 1.
		InternalBlendAlpha = FMath::Clamp<float>(InternalBlendAlpha, 0.f, 1.f);

		PropagateInputProperties(Context.AnimInstanceProxy->GetAnimInstanceObject());
	}
	else
	{
		InternalBlendAlpha = 0.f;
	}

	if(const UAnimInstance* AnimInstance = Cast<UAnimInstance>(Context.GetAnimInstanceObject()))
	{
		(void)UpdateControlRigIfNeeded(AnimInstance, Context.AnimInstanceProxy->GetRequiredBones());
	}

	UpdateControlRigRefPoseIfNeeded(Context.AnimInstanceProxy);
	FAnimNode_ControlRigBase::Update_AnyThread(Context);

	TRACE_ANIM_NODE_VALUE(Context, TEXT("Class"), *GetNameSafe(ControlRigClass.Get()));
}

void FAnimNode_ControlRig::Initialize_AnyThread(const FAnimationInitializeContext& Context)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_FUNC()

	FAnimNode_ControlRigBase::Initialize_AnyThread(Context);

	if (ControlRig)
	{
		//Don't Inititialize the Control Rig here it may have the wrong VM on the CDO
		SetTargetInstance(ControlRig);
		ControlRig->RequestInit();
		bControlRigRequiresInitialization = true;
		LastBonesSerialNumberForCacheBones = 0;
	}
	else
	{
		SetTargetInstance(nullptr);
	}

	AlphaBoolBlend.Reinitialize();
	AlphaScaleBiasClamp.Reinitialize();
}

void FAnimNode_ControlRig::CacheBones_AnyThread(const FAnimationCacheBonesContext& Context)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_FUNC()

	// make sure the inputs on the node are evaluated before propagating the inputs
	GetEvaluateGraphExposedInputs().Execute(Context);

	// we also need access to the properties when running construction event
	PropagateInputProperties(Context.AnimInstanceProxy->GetAnimInstanceObject());

	// update the control rig instance just in case the dynamic control rig class has changed
	if(const UAnimInstance* AnimInstance = Cast<UAnimInstance>(Context.GetAnimInstanceObject()))
	{
		(void)UpdateControlRigIfNeeded(AnimInstance, Context.AnimInstanceProxy->GetRequiredBones());
	}

	FAnimNode_ControlRigBase::CacheBones_AnyThread(Context);

	FBoneContainer& RequiredBones = Context.AnimInstanceProxy->GetRequiredBones();
	InputToControlIndex.Reset();

	if(RequiredBones.IsValid())
	{
		RefPoseSetterHash.Reset();

		auto CacheMapping = [&](const TMap<FName, FName>& InMapping, FCurveMappings& InCurveMappings,
			const FAnimationCacheBonesContext& InContext, URigHierarchy* InHierarchy)
		{
			for (auto Iter = InMapping.CreateConstIterator(); Iter; ++Iter)
			{
				// we need to have list of variables using pin
				const FName SourcePath = Iter.Key();
				const FName TargetPath = Iter.Value();

				if (SourcePath != NAME_None && TargetPath != NAME_None)
				{
					InCurveMappings.Add(SourcePath, TargetPath);

					if(InHierarchy)
					{
						const FRigElementKey Key(TargetPath, ERigElementType::Control);
						if(const FRigControlElement* ControlElement = InHierarchy->Find<FRigControlElement>(Key))
						{
							InputToControlIndex.Add(TargetPath, ControlElement->GetIndex());
							continue;
						}
					}
				}

				// @todo: should we clear the item if not found?
			}
		};

		URigHierarchy* Hierarchy = nullptr;
		if(UControlRig* CurrentControlRig = GetControlRig())
		{
			Hierarchy = CurrentControlRig->GetHierarchy();
		}

		CacheMapping(InputMapping, InputCurveMappings, Context, Hierarchy);
		CacheMapping(OutputMapping, OutputCurveMappings, Context, Hierarchy);
	}
}

void FAnimNode_ControlRig::Evaluate_AnyThread(FPoseContext & Output)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_FUNC()
	ANIM_MT_SCOPE_CYCLE_COUNTER_VERBOSE(ControlRig, !IsInGameThread());

	// evaluate 
	FAnimNode_ControlRigBase::Evaluate_AnyThread(Output);
}

void FAnimNode_ControlRig::PostSerialize(const FArchive& Ar)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_FUNC()
}

UClass* FAnimNode_ControlRig::GetTargetClass() const
{
	if(ControlRigClass)
	{
		return ControlRigClass;
	}
	return DefaultControlRigClass;
}

void FAnimNode_ControlRig::UpdateInput(UControlRig* InControlRig, FPoseContext& InOutput)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_FUNC()

	FAnimNode_ControlRigBase::UpdateInput(InControlRig, InOutput);

	// now go through variable mapping table and see if anything is mapping through input
	if (InputMapping.Num() > 0 && InControlRig)
	{
		UE::Anim::FCurveUtils::BulkGet(InOutput.Curve, InputCurveMappings, 
			[&InControlRig](const FControlRigCurveMapping& InBulkElement, float InValue)
			{
				FRigVMExternalVariable Variable = InControlRig->GetPublicVariableByName(InBulkElement.SourceName);
				if (!Variable.bIsReadOnly && Variable.TypeName == TEXT("float"))
				{
					Variable.SetValue<float>(InValue);
				}
				else
				{
					UE_LOG(LogAnimation, Warning, TEXT("[%s] Missing Input Variable [%s]"), *GetNameSafe(InControlRig->GetClass()), *InBulkElement.SourceName.ToString());
				}
			});
	}
}

void FAnimNode_ControlRig::UpdateOutput(UControlRig* InControlRig, FPoseContext& InOutput)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_FUNC()

	FAnimNode_ControlRigBase::UpdateOutput(InControlRig, InOutput);

	if (OutputMapping.Num() > 0 && InControlRig)
	{
		UE::Anim::FCurveUtils::BulkSet(InOutput.Curve, OutputCurveMappings, 
			[&InControlRig](const FControlRigCurveMapping& InBulkElement) -> float
			{
				FRigVMExternalVariable Variable = InControlRig->GetPublicVariableByName(InBulkElement.SourceName);
				if (Variable.TypeName == TEXT("float"))
				{
					return Variable.GetValue<float>();
				}
				else
				{
					UE_LOG(LogAnimation, Warning, TEXT("[%s] Missing Output Variable [%s]"), *GetNameSafe(InControlRig->GetClass()), *InBulkElement.SourceName.ToString());
				}
				
				return 0.0f;
			});
	}
}

void FAnimNode_ControlRig::SetControlRigClass(TSubclassOf<UControlRig> InControlRigClass)
{
	if(DefaultControlRigClass == nullptr)
	{
		DefaultControlRigClass = ControlRigClass;
	}

	// this may be setting an invalid runtime rig class,
	// which will be validated during UpdateControlRigIfNeeded
	ControlRigClass = InControlRigClass;
}

bool FAnimNode_ControlRig::UpdateControlRigIfNeeded(const UAnimInstance* InAnimInstance, const FBoneContainer& InRequiredBones)
{
	if (UClass* ExpectedClass = GetTargetClass())
	{
		if(ControlRig != nullptr)
		{
			if(ControlRig->GetClass() != ExpectedClass)
			{
				UControlRig* NewControlRig = nullptr;

				auto ReportErrorAndSwitchToDefaultRig = [this, InAnimInstance, InRequiredBones, ExpectedClass](const FString& InMessage) -> bool
				{
					static constexpr TCHAR Format[] =  TEXT("[%s] Cannot switch to runtime rig class '%s' - reverting to default. %s");
					UE_LOG(LogControlRig, Warning, Format, *InAnimInstance->GetPathName(), *ExpectedClass->GetName(), *InMessage);

					// mark the class to be known - and nullptr - indicating that it is not supported.
					ControlRigPerClass.FindOrAdd(ExpectedClass, nullptr);

					// fall back to the default control rig and switch to that
					ControlRigClass = nullptr;
					
					return UpdateControlRigIfNeeded(InAnimInstance, InRequiredBones);
				};

				// if we are reacting to a programmatic change
				// we need to perform validation between the two control rigs (old and new)
				if((ControlRigClass == ExpectedClass) &&
					DefaultControlRigClass &&
					(ExpectedClass != DefaultControlRigClass))
				{
					// check if we already created this before
					if(const TObjectPtr<UControlRig>* ExistingControlRig = ControlRigPerClass.Find(ExpectedClass))
					{
						NewControlRig = *ExistingControlRig;

						// the existing control rig is nullptr indicates that the class is not supported.
						// the warning will have been logged before - so it's not required to log it again.
						if(NewControlRig == nullptr)
						{
							// fall back to the default control rig and switch to that
							ControlRigClass = nullptr;
							return UpdateControlRigIfNeeded(InAnimInstance, InRequiredBones);
						}
					}
					else
					{
						if(ExpectedClass->IsNative())
						{
							static constexpr TCHAR Format[] = TEXT("Class '%s' is not supported (is it native).");
							return ReportErrorAndSwitchToDefaultRig(FString::Printf(Format, *ExpectedClass->GetName()));
						}
						
						// compare the two classes and make sure that the expected class is a super set in terms of
						// user defined properties.
						for (TFieldIterator<FProperty> PropertyIt(ControlRigClass); PropertyIt; ++PropertyIt)
						{
							const FProperty* OldProperty = *PropertyIt;
							if(OldProperty->IsNative())
							{
								continue;
							}

							const FProperty* NewProperty = ExpectedClass->FindPropertyByName(OldProperty->GetFName());
							if(NewProperty == nullptr)
							{
								static constexpr TCHAR Format[] = TEXT("Property / Variable '%s' is missing.");
								return ReportErrorAndSwitchToDefaultRig(FString::Printf(Format, *OldProperty->GetName()));
							}

							if(!NewProperty->SameType(OldProperty))
							{
								FString OldExtendedCPPType, NewExtendedCPPType;
								const FString OldCPPType = OldProperty->GetCPPType(&OldExtendedCPPType);
								const FString NewCPPType = NewProperty->GetCPPType(&NewExtendedCPPType);
								static constexpr TCHAR Format[] = TEXT("Property / Variable '%s' has incorrect type (is '%s', expected '%s').");
								return ReportErrorAndSwitchToDefaultRig(FString::Printf(Format, *NewProperty->GetName(), *(NewCPPType + NewExtendedCPPType), *(OldCPPType + OldExtendedCPPType)));
							}
						}
						
						// create a new control rig using the new class
						{
							// Let's make sure the GC isn't running when we try to create a new Control Rig.
							FGCScopeGuard GCGuard;
							
							NewControlRig = NewObject<UControlRig>(InAnimInstance->GetOwningComponent(), ExpectedClass);
							
							// If the object was created on a non-game thread, clear the async flag immediately, so that it can be
							// garbage collected in the future. 
							(void)NewControlRig->AtomicallyClearInternalFlags(EInternalObjectFlags::Async);
														
							ControlRig->SetObjectBinding(MakeShared<FControlRigObjectBinding>());
							ControlRig->GetObjectBinding()->BindToObject(InAnimInstance->GetOwningComponent());
							NewControlRig->Initialize(true);
							NewControlRig->RequestInit();
						}

						// temporarily set the new control rig to be the target instance
						TGuardValue<TObjectPtr<UObject>> TargetInstanceGuard(TargetInstance, NewControlRig);

						// propagate all variable inputs
						PropagateInputProperties(InAnimInstance);

						// run construction on the rig
						NewControlRig->Execute(FRigUnit_PrepareForExecution::EventName);

						const URigHierarchy* OldHierarchy = ControlRig->GetHierarchy();
						const URigHierarchy* NewHierarchy = NewControlRig->GetHierarchy();

						// now compare the two rigs - we need to check bone hierarchy compatibility.
						const TArray<FRigElementKey> OldBoneKeys = OldHierarchy->GetBoneKeys(false);
						const TArray<FRigElementKey> NewBoneKeys = NewHierarchy->GetBoneKeys(false);
						for(const FRigElementKey& BoneKey : OldBoneKeys)
						{
							if(!NewBoneKeys.Contains(BoneKey))
							{
								static constexpr TCHAR Format[] = TEXT("Bone '%s' is missing from the rig.");
								return ReportErrorAndSwitchToDefaultRig(FString::Printf(Format, *BoneKey.Name.ToString()));
							}
						}

						// we also need to check curve hierarchy compatibility.
						const TArray<FRigElementKey> OldCurveKeys = OldHierarchy->GetCurveKeys();
						const TArray<FRigElementKey> NewCurveKeys = NewHierarchy->GetCurveKeys();
						for(const FRigElementKey& CurveKey : OldCurveKeys)
						{
							if(!NewCurveKeys.Contains(CurveKey))
							{
								static constexpr TCHAR Format[] = TEXT("Curve '%s' is missing from the rig.");
								return ReportErrorAndSwitchToDefaultRig(FString::Printf(Format, *CurveKey.Name.ToString()));
							}
						}

						// we also need to check that potentially exposed controls match
						for (int32 PropIdx = 0; PropIdx < DestPropertyNames.Num(); ++PropIdx)
						{
							if(const FRigControlElement* OldControlElement = ControlRig->FindControl(DestPropertyNames[PropIdx]))
							{
								const FRigControlElement* NewControlElement = NewControlRig->FindControl(DestPropertyNames[PropIdx]);
								if(NewControlElement == nullptr)
								{
									static constexpr TCHAR Format[] = TEXT("Control '%s' is missing from the rig.");
									return ReportErrorAndSwitchToDefaultRig(FString::Printf(Format, *DestPropertyNames[PropIdx].ToString()));
								}

								if(NewControlElement->Settings.ControlType != OldControlElement->Settings.ControlType)
								{
									static const UEnum* ControlTypeEnum = StaticEnum<ERigControlType>();
									const FString OldType = ControlTypeEnum->GetDisplayNameTextByValue((int64)OldControlElement->Settings.ControlType).ToString();
									const FString NewType = ControlTypeEnum->GetDisplayNameTextByValue((int64)NewControlElement->Settings.ControlType).ToString();
									static constexpr TCHAR Format[] = TEXT("Control '%s' has the incorrect type (is '%s', expected '%s').");
									return ReportErrorAndSwitchToDefaultRig(FString::Printf(Format, *DestPropertyNames[PropIdx].ToString(), *NewType, *OldType));
								}
							}
						}

						// fall through: we have a compatible new control rig, let's just use that.
						ControlRigPerClass.FindOrAdd(NewControlRig->GetClass(), NewControlRig);
					}
				}

				// stop listening to the rig, store it for reuse
				ControlRig->OnInitialized_AnyThread().RemoveAll(this);
				ControlRigPerClass.FindOrAdd(ControlRig->GetClass(), ControlRig);
				ControlRig = nullptr;

				if(NewControlRig)
				{
					Swap(NewControlRig, ControlRig);
				}
			}
			else
			{
				// we have a control rig of the right class
				return false;
			}
		}

		if(ControlRig == nullptr)
		{
			// Let's make sure the GC isn't running when we try to create a new Control Rig.
			FGCScopeGuard GCGuard;
			
			ControlRig = NewObject<UControlRig>(InAnimInstance->GetOwningComponent(), ExpectedClass);
			(void)ControlRig->AtomicallyClearInternalFlags(EInternalObjectFlags::Async);
			
			ControlRig->SetObjectBinding(MakeShared<FControlRigObjectBinding>());
			ControlRig->GetObjectBinding()->BindToObject(InAnimInstance->GetOwningComponent());
			ControlRig->Initialize(true);
			ControlRig->RequestInit();
		}
		RefPoseSetterHash.Reset();
		ControlRig->OnInitialized_AnyThread().AddRaw(this, &FAnimNode_ControlRig::HandleOnInitialized_AnyThread);

		UpdateInputOutputMappingIfRequired(ControlRig, InRequiredBones);

		return true;
	}
	return false;
}

void FAnimNode_ControlRig::UpdateControlRigRefPoseIfNeeded(const FAnimInstanceProxy* InProxy, bool bIncludePoseInHash)
{
	if(!bSetRefPoseFromSkeleton)
	{
		return;
	}

	int32 ExpectedHash = 0;
	ExpectedHash = HashCombine(ExpectedHash, (int32)reinterpret_cast<uintptr_t>(InProxy->GetAnimInstanceObject()));
	ExpectedHash = HashCombine(ExpectedHash, (int32)reinterpret_cast<uintptr_t>(InProxy->GetSkelMeshComponent()));

	if(InProxy->GetSkelMeshComponent())
	{
		ExpectedHash = HashCombine(ExpectedHash, (int32)reinterpret_cast<uintptr_t>(InProxy->GetSkelMeshComponent()->GetSkeletalMeshAsset()));
	}

	if(bIncludePoseInHash)
	{
		FMemMark Mark(FMemStack::Get());
		FCompactPose RefPose;
		RefPose.ResetToRefPose(InProxy->GetRequiredBones());

		for(const FCompactPoseBoneIndex& BoneIndex : RefPose.ForEachBoneIndex())
		{
			const FTransform& Transform = RefPose.GetRefPose(BoneIndex);
			const FQuat Rotation = Transform.GetRotation();

			ExpectedHash = HashCombine(ExpectedHash, GetTypeHash(Transform.GetTranslation()));
			ExpectedHash = HashCombine(ExpectedHash, GetTypeHash(FVector4(Rotation.X, Rotation.Y, Rotation.Z, Rotation.W)));
			ExpectedHash = HashCombine(ExpectedHash, GetTypeHash(Transform.GetScale3D()));
		}

		if(RefPoseSetterHash.IsSet() && (ExpectedHash == RefPoseSetterHash.GetValue()))
		{
			return;
		}

		ControlRig->SetBoneInitialTransformsFromCompactPose(&RefPose);
	}
	else
	{
		if(RefPoseSetterHash.IsSet() && (ExpectedHash == RefPoseSetterHash.GetValue()))
		{
			return;
		}

		ControlRig->SetBoneInitialTransformsFromAnimInstanceProxy(InProxy);
	}
	
	RefPoseSetterHash = ExpectedHash;
}

void FAnimNode_ControlRig::SetIOMapping(bool bInput, const FName& SourceProperty, const FName& TargetCurve)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_FUNC()

	UClass* TargetClass = GetTargetClass();
	if (TargetClass)
	{
		UControlRig* CDO = TargetClass->GetDefaultObject<UControlRig>();
		if (CDO)
		{
			TMap<FName, FName>& MappingData = (bInput) ? InputMapping : OutputMapping;

			// if it's valid as of now, we add it
			bool bIsReadOnly = CDO->GetPublicVariableByName(SourceProperty).bIsReadOnly;
			if (!bInput || !bIsReadOnly)
			{
				if (TargetCurve == NAME_None)
				{
					MappingData.Remove(SourceProperty);
				}
				else
				{
					MappingData.FindOrAdd(SourceProperty) = TargetCurve;
				}
			}
		}
	}
}

FName FAnimNode_ControlRig::GetIOMapping(bool bInput, const FName& SourceProperty) const
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_FUNC()

	const TMap<FName, FName>& MappingData = (bInput) ? InputMapping : OutputMapping;
	if (const FName* NameFound = MappingData.Find(SourceProperty))
	{
		return *NameFound;
	}

	return NAME_None;
}

namespace AnimNodeLocals
{

const TCHAR* UseFunctionsName = TEXT("ControlRig.AnimNode.UseFunctions");

static bool bUseFunctions = false;
static FAutoConsoleVariableRef CVarUseCachedFunctions(
   UseFunctionsName,
   bUseFunctions,
   TEXT("Cache and use propagate functions.")
   );

template<typename ValueType, typename HierarchyValueType = ValueType>
void SetControlValue(FRigControlElement* InControlElement, FProperty* InSourceProperty, URigHierarchy* InTargetHierarchy, const UObject* InSourceInstance)
{
	const ValueType* ValuePtr = InSourceProperty->ContainerPtrToValuePtr<ValueType>(InSourceInstance);
	const FRigControlValue Value = FRigControlValue::Make<HierarchyValueType>(*ValuePtr);
	InTargetHierarchy->SetControlValue(InControlElement, Value, ERigControlValueType::Current);
}

template<typename ValueType, typename VariableValueType = ValueType>
void SetVariableValue(FRigVMExternalVariable& InVariable, FProperty* InSourceProperty, const UObject* InSourceInstance)
{
	const ValueType* ValuePtr = InSourceProperty->ContainerPtrToValuePtr<ValueType>(InSourceInstance);
	InVariable.SetValue<VariableValueType>(*ValuePtr);
}

}

void FAnimNode_ControlRig::AddUpdateFunction(PropertyUpdateFunction&& InFunction)
{
	UpdateFunctions.Add( MoveTemp(InFunction) );
}

void FAnimNode_ControlRig::AddControlFunction(FRigControlElement* InControlElement, FProperty* InSourceProperty, URigHierarchy* InTargetHierarchy)
{
	using namespace AnimNodeLocals;
	
	switch(InControlElement->Settings.ControlType)
	{
		case ERigControlType::Bool:
		{
			if (ensure(CastField<FBoolProperty>(InSourceProperty)))
			{
				return AddUpdateFunction([InSourceProperty, InTargetHierarchy, InControlElement](const UObject* InSourceInstance)
				{
					SetControlValue<bool>(InControlElement, InSourceProperty, InTargetHierarchy, InSourceInstance);
				});
			}
			break;
		}
		case ERigControlType::Float:
		case ERigControlType::ScaleFloat:
		{
			if(ensure(CastField<FFloatProperty>(InSourceProperty)))
			{
				return AddUpdateFunction([InSourceProperty, InTargetHierarchy, InControlElement](const UObject* InSourceInstance)
				{
					SetControlValue<float>(InControlElement, InSourceProperty, InTargetHierarchy, InSourceInstance);
				});
			}
			break;
		}
		case ERigControlType::Integer:
		{
			if(ensure(CastField<FIntProperty>(InSourceProperty)))
			{
				return AddUpdateFunction([InSourceProperty, InTargetHierarchy, InControlElement](const UObject* InSourceInstance)
				{
					SetControlValue<int32>(InControlElement, InSourceProperty, InTargetHierarchy, InSourceInstance);
				});
			}
			break;
		}
		case ERigControlType::Vector2D:
		{
			FStructProperty* StructProperty = CastField<FStructProperty>(InSourceProperty);
			if(ensure(StructProperty))
			{
				if(ensure(StructProperty->Struct == TBaseStructure<FVector2D>::Get()))
				{
					return AddUpdateFunction([InSourceProperty, InTargetHierarchy, InControlElement](const UObject* InSourceInstance)
					{
						SetControlValue<FVector2D>(InControlElement, InSourceProperty, InTargetHierarchy, InSourceInstance);
					});
				}
			}
			break;
		}
		case ERigControlType::Position:
		case ERigControlType::Scale:
		{
			FStructProperty* StructProperty = CastField<FStructProperty>(InSourceProperty);
			if(ensure(StructProperty))
			{
				if(ensure(StructProperty->Struct == TBaseStructure<FVector>::Get()))
				{
					return AddUpdateFunction([InSourceProperty, InTargetHierarchy, InControlElement](const UObject* InSourceInstance)
					{
						SetControlValue<FVector>(InControlElement, InSourceProperty, InTargetHierarchy, InSourceInstance);
					});
				}
			}
			break;
		}
		case ERigControlType::Rotator:
		{
			FStructProperty* StructProperty = CastField<FStructProperty>(InSourceProperty);
			if(ensure(StructProperty))
			{
				if(ensure(StructProperty->Struct == TBaseStructure<FRotator>::Get()))
				{
					return AddUpdateFunction([InSourceProperty, InTargetHierarchy, InControlElement](const UObject* InSourceInstance)
					{
						SetControlValue<FRotator>(InControlElement, InSourceProperty, InTargetHierarchy, InSourceInstance);
					});
				}
			}
			break;
		}
		case ERigControlType::Transform:
		{
			FStructProperty* StructProperty = CastField<FStructProperty>(InSourceProperty);
			if(ensure(StructProperty))
			{
				if(ensure(StructProperty->Struct == TBaseStructure<FTransform>::Get()))
				{
					return AddUpdateFunction([InSourceProperty, InTargetHierarchy, InControlElement](const UObject* InSourceInstance)
	                {
						SetControlValue<FTransform>(InControlElement, InSourceProperty, InTargetHierarchy, InSourceInstance);
	                });
				}
			}
			break;
		}
		case ERigControlType::TransformNoScale:
		{
			FStructProperty* StructProperty = CastField<FStructProperty>(InSourceProperty);
			if(ensure(StructProperty))
			{
				if(ensure(StructProperty->Struct == TBaseStructure<FTransform>::Get()))
				{
					return AddUpdateFunction([InSourceProperty, InTargetHierarchy, InControlElement](const UObject* InSourceInstance)
					{
						SetControlValue<FTransform, FTransformNoScale>(InControlElement, InSourceProperty, InTargetHierarchy, InSourceInstance);
					});
				}
			}
			break;
		}
		case ERigControlType::EulerTransform:
		{
			FStructProperty* StructProperty = CastField<FStructProperty>(InSourceProperty);
			if(ensure(StructProperty))
			{
				if(ensure(StructProperty->Struct == TBaseStructure<FTransform>::Get()))
				{
					return AddUpdateFunction([InSourceProperty, InTargetHierarchy, InControlElement](const UObject* InSourceInstance)
					{
						const FTransform* ValuePtr = InSourceProperty->ContainerPtrToValuePtr<FTransform>(InSourceInstance);
						const FRigControlValue Value = FRigControlValue::Make<FEulerTransform>(FEulerTransform(*ValuePtr));
						InTargetHierarchy->SetControlValue(InControlElement, Value, ERigControlValueType::Current);
					});
				}
			}
			break;
		}
		default:
		{
			checkNoEntry();
		}
	}
}

void FAnimNode_ControlRig::AddVariableFunction(const FRigVMExternalVariable& InVariable, FProperty* InSourceProperty)
{
	using namespace AnimNodeLocals;
	
	const int32 VariableIndex = Variables.Add(InVariable);
	
	if (CastField<FBoolProperty>(InSourceProperty) && InVariable.TypeName == RigVMTypeUtils::TypeName::Bool)
	{
		return AddUpdateFunction([InSourceProperty, this, VariableIndex](const UObject* InSourceInstance)
		{
			SetVariableValue<bool>(Variables[VariableIndex], InSourceProperty, InSourceInstance);
		});
	}
	else if (CastField<FFloatProperty>(InSourceProperty) && (InVariable.TypeName == RigVMTypeUtils::TypeName::Float || InVariable.TypeName == RigVMTypeUtils::TypeName::Double))
	{
		if(InVariable.TypeName == RigVMTypeUtils::TypeName::Float)
		{
			return AddUpdateFunction([InSourceProperty, this, VariableIndex](const UObject* InSourceInstance)
			{
				SetVariableValue<float>(Variables[VariableIndex], InSourceProperty, InSourceInstance);
			});
		}
		else
		{
			return AddUpdateFunction([InSourceProperty, this, VariableIndex](const UObject* InSourceInstance)
			{
				SetVariableValue<float, double>(Variables[VariableIndex], InSourceProperty, InSourceInstance);
			});
		}
	}
	else if (CastField<FDoubleProperty>(InSourceProperty) && (InVariable.TypeName == RigVMTypeUtils::TypeName::Float || InVariable.TypeName == RigVMTypeUtils::TypeName::Double))
	{
		if(InVariable.TypeName == RigVMTypeUtils::TypeName::Float)
		{
			return AddUpdateFunction([InSourceProperty, this, VariableIndex](const UObject* InSourceInstance)
			{
				SetVariableValue<double, float>(Variables[VariableIndex], InSourceProperty, InSourceInstance);
			});
		}
		else
		{
			return AddUpdateFunction([InSourceProperty, this, VariableIndex](const UObject* InSourceInstance)
			{
				SetVariableValue<double>(Variables[VariableIndex], InSourceProperty, InSourceInstance);
			});
		}
	}
	else if (CastField<FIntProperty>(InSourceProperty) && InVariable.TypeName == RigVMTypeUtils::TypeName::Int32)
	{
		return AddUpdateFunction([InSourceProperty, this, VariableIndex](const UObject* InSourceInstance)
		{
			SetVariableValue<int32>(Variables[VariableIndex], InSourceProperty, InSourceInstance);
		});
	}
	else if (CastField<FNameProperty>(InSourceProperty) && InVariable.TypeName == RigVMTypeUtils::TypeName::FName)
	{
		return AddUpdateFunction([InSourceProperty, this, VariableIndex](const UObject* InSourceInstance)
		{
			SetVariableValue<FName>(Variables[VariableIndex], InSourceProperty, InSourceInstance);
		});
	}
	else if (CastField<FNameProperty>(InSourceProperty) && InVariable.TypeName == RigVMTypeUtils::TypeName::FString)
	{
		return AddUpdateFunction([InSourceProperty, this, VariableIndex](const UObject* InSourceInstance)
		{
			SetVariableValue<FString>(Variables[VariableIndex], InSourceProperty, InSourceInstance);
		});
	}
	else if (FStructProperty* StructProperty = CastField<FStructProperty>(InSourceProperty))
	{
		return AddUpdateFunction([StructProperty, this, VariableIndex](const UObject* InSourceInstance)
		{
			const uint8* SrcPtr = StructProperty->ContainerPtrToValuePtr<uint8>(InSourceInstance);
			StructProperty->Struct->CopyScriptStruct(Variables[VariableIndex].Memory, SrcPtr, 1);
		});
	}
	else if(FArrayProperty* ArrayProperty = CastField<FArrayProperty>(InSourceProperty))
	{
		if(ensure(ArrayProperty->SameType(InVariable.Property)))
		{
			return AddUpdateFunction([ArrayProperty, this, VariableIndex](const UObject* InSourceInstance)
			{
				const uint8* SrcPtr = ArrayProperty->ContainerPtrToValuePtr<uint8>(InSourceInstance);
				ArrayProperty->CopyCompleteValue(Variables[VariableIndex].Memory, SrcPtr);
			});
		}
	}
	else if(FObjectProperty* ObjectProperty = CastField<FObjectProperty>(InSourceProperty))
	{
		if(ensure(ObjectProperty->SameType(InVariable.Property)))
		{
			return AddUpdateFunction([ObjectProperty, this, VariableIndex](const UObject* InSourceInstance)
			{
				const uint8* SrcPtr = ObjectProperty->ContainerPtrToValuePtr<uint8>(InSourceInstance);
				ObjectProperty->CopyCompleteValue(Variables[VariableIndex].Memory, SrcPtr);
			});
		}
	}
	else if(FEnumProperty* EnumProperty = CastField<FEnumProperty>(InSourceProperty))
	{
		if(ensure(EnumProperty->SameType(InVariable.Property)))
		{
			return AddUpdateFunction([EnumProperty, this, VariableIndex](const UObject* InSourceInstance)
			{
				const uint8* SrcPtr = EnumProperty->ContainerPtrToValuePtr<uint8>(InSourceInstance);
				EnumProperty->CopyCompleteValue(Variables[VariableIndex].Memory, SrcPtr);
			});
		}
	}
	else
	{
		ensureMsgf(false, TEXT("Property %s type %s not recognized"), *InSourceProperty->GetName(), *InSourceProperty->GetCPPType());
	}
}

void FAnimNode_ControlRig::InitializeProperties(const UObject* InSourceInstance, UClass* InTargetClass)
{
	// Build property lists
	SourceProperties.Reset(SourcePropertyNames.Num());
	DestProperties.Reset(SourcePropertyNames.Num());
	UpdateFunctions.Reset(SourcePropertyNames.Num());
	Variables.Reset();

	check(SourcePropertyNames.Num() == DestPropertyNames.Num());

	UControlRig* TargetControlRig = Cast<UControlRig>(TargetInstance);
	URigHierarchy* TargetHierarchy = TargetControlRig ? TargetControlRig->GetHierarchy() : nullptr;

	const UClass* SourceClass = InSourceInstance->GetClass();
	for (int32 Idx = 0; Idx < SourcePropertyNames.Num(); ++Idx)
	{
		const FName& SourceName = SourcePropertyNames[Idx];

		FProperty* SourceProperty = FindFProperty<FProperty>(SourceClass, SourceName);
		SourceProperties.Add(SourceProperty);
		DestProperties.Add(nullptr);

		if (AnimNodeLocals::bUseFunctions)
        {
			if (TargetHierarchy && SourceProperty)
			{
				const FName& DestPropertyName = DestPropertyNames[Idx];
				if(FRigControlElement* ControlElement = TargetControlRig->FindControl(DestPropertyName))
				{
					AddControlFunction(ControlElement, SourceProperty, TargetHierarchy);
				}
				else
				{
					const FRigVMExternalVariable Variable = TargetControlRig->GetPublicVariableByName(DestPropertyName);
					if (Variable.IsValid() && !Variable.bIsReadOnly)
					{
						AddVariableFunction(Variable, SourceProperty);
					}
				}
			}
        }
	}
}

void FAnimNode_ControlRig::PropagateInputProperties(const UObject* InSourceInstance)
{
	DECLARE_SCOPE_HIERARCHICAL_COUNTER_FUNC()
	QUICK_SCOPE_CYCLE_COUNTER(STAT_AnimNode_ControlRig_PropagateInputProperties);

	if (!InSourceInstance)
	{
		return;
	}
	
	UControlRig* TargetControlRig = Cast<UControlRig>(TargetInstance);
	if (!TargetControlRig)
	{
		return;
	}
	
	URigHierarchy* TargetHierarchy = TargetControlRig->GetHierarchy();
	if (!TargetHierarchy)
	{
		return;
	}

	if (AnimNodeLocals::bUseFunctions && !UpdateFunctions.IsEmpty())
	{
		Algo::ForEach(UpdateFunctions, [InSourceInstance](const PropertyUpdateFunction& InFunc)
		{
			InFunc(InSourceInstance);
		});
	}
	else
	{
		PropagateInputPropertiesNoCache(InSourceInstance, TargetControlRig, TargetHierarchy);
	}
}

void FAnimNode_ControlRig::PropagateInputPropertiesNoCache(
	const UObject* InSourceInstance,
	const UControlRig* InTargetControlRig,
	URigHierarchy* InTargetHierarchy)
{
	check(SourceProperties.Num() == DestProperties.Num());
	
	for (int32 PropIdx = 0; PropIdx < SourceProperties.Num(); ++PropIdx)
	{
		FProperty* CallerProperty = SourceProperties[PropIdx];

		if(FRigControlElement* ControlElement = InTargetControlRig->FindControl(DestPropertyNames[PropIdx]))
		{
			const uint8* SrcPtr = CallerProperty->ContainerPtrToValuePtr<uint8>(InSourceInstance);

			bool bIsValid = false;
			FRigControlValue Value;
			switch(ControlElement->Settings.ControlType)
			{
				case ERigControlType::Bool:
				{
					if(ensure(CastField<FBoolProperty>(CallerProperty)))
					{
						Value = FRigControlValue::Make<bool>(*(bool*)SrcPtr);
						bIsValid = true;
					}
					break;
				}
				case ERigControlType::Float:
				case ERigControlType::ScaleFloat:
				{
					if(ensure(CastField<FFloatProperty>(CallerProperty)))
					{
						Value = FRigControlValue::Make<float>(*(float*)SrcPtr);
						bIsValid = true;
					}
					break;
				}
				case ERigControlType::Integer:
				{
					if(ensure(CastField<FIntProperty>(CallerProperty)))
					{
						Value = FRigControlValue::Make<int32>(*(int32*)SrcPtr);
						bIsValid = true;
					}
					break;
				}
				case ERigControlType::Vector2D:
				{
					FStructProperty* StructProperty = CastField<FStructProperty>(CallerProperty);
					if(ensure(StructProperty))
					{
						if(ensure(StructProperty->Struct == TBaseStructure<FVector2D>::Get()))
						{
							const FVector2D& SrcVector = *(FVector2D*)SrcPtr;
							Value = FRigControlValue::Make<FVector2D>(SrcVector);
							bIsValid = true;
						}
					}
					break;
				}
				case ERigControlType::Position:
				case ERigControlType::Scale:
				{
					FStructProperty* StructProperty = CastField<FStructProperty>(CallerProperty);
					if(ensure(StructProperty))
					{
						if(ensure(StructProperty->Struct == TBaseStructure<FVector>::Get()))
						{
							const FVector& SrcVector = *(FVector*)SrcPtr;  
							Value = FRigControlValue::Make<FVector>(SrcVector);
							bIsValid = true;
						}
					}
					break;
				}
				case ERigControlType::Rotator:
				{
					FStructProperty* StructProperty = CastField<FStructProperty>(CallerProperty);
					if(ensure(StructProperty))
					{
						if(ensure(StructProperty->Struct == TBaseStructure<FRotator>::Get()))
						{
							const FRotator& SrcRotator = *(FRotator*)SrcPtr;
							Value = FRigControlValue::Make<FRotator>(SrcRotator);
							bIsValid = true;
						}
					}
					break;
				}
				case ERigControlType::Transform:
				{
					FStructProperty* StructProperty = CastField<FStructProperty>(CallerProperty);
					if(ensure(StructProperty))
					{
						if(ensure(StructProperty->Struct == TBaseStructure<FTransform>::Get()))
						{
							const FTransform& SrcTransform = *(FTransform*)SrcPtr;  
							Value = FRigControlValue::Make<FTransform>(SrcTransform);
							bIsValid = true;
						}
					}
					break;
				}
				case ERigControlType::TransformNoScale:
				{
					FStructProperty* StructProperty = CastField<FStructProperty>(CallerProperty);
					if(ensure(StructProperty))
					{
						if(ensure(StructProperty->Struct == TBaseStructure<FTransform>::Get()))
						{
							const FTransform& SrcTransform = *(FTransform*)SrcPtr;  
							Value = FRigControlValue::Make<FTransformNoScale>(SrcTransform);
							bIsValid = true;
						}
					}
					break;
				}
				case ERigControlType::EulerTransform:
				{
					FStructProperty* StructProperty = CastField<FStructProperty>(CallerProperty);
					if(ensure(StructProperty))
					{
						if(ensure(StructProperty->Struct == TBaseStructure<FTransform>::Get()))
						{
							const FTransform& SrcTransform = *(FTransform*)SrcPtr;  
							Value = FRigControlValue::Make<FEulerTransform>(FEulerTransform(SrcTransform));
							bIsValid = true;
						}
					}
					break;
				}
				default:
				{
					checkNoEntry();
				}
			}

			if(bIsValid)
			{
				InTargetHierarchy->SetControlValue(ControlElement, Value, ERigControlValueType::Current);
			}
			continue;
		}

		FRigVMExternalVariable Variable = InTargetControlRig->GetPublicVariableByName(DestPropertyNames[PropIdx]);
		if(Variable.IsValid())
		{
			if (Variable.bIsReadOnly)
			{
				continue;
			}

			const uint8* SrcPtr = CallerProperty->ContainerPtrToValuePtr<uint8>(InSourceInstance);

			if (CastField<FBoolProperty>(CallerProperty) != nullptr && Variable.TypeName == RigVMTypeUtils::TypeName::Bool)
			{
				const bool Value = *(const bool*)SrcPtr;
				Variable.SetValue<bool>(Value);
			}
			else if (CastField<FFloatProperty>(CallerProperty) != nullptr && (Variable.TypeName == RigVMTypeUtils::TypeName::Float ||  Variable.TypeName == RigVMTypeUtils::TypeName::Double))
			{
				const float Value = *(const float*)SrcPtr;
				if(Variable.TypeName == RigVMTypeUtils::TypeName::Float)
				{
					Variable.SetValue<float>(Value);
				}
				else
				{
					Variable.SetValue<double>(Value);
				}
			}
			else if (CastField<FDoubleProperty>(CallerProperty) != nullptr && (Variable.TypeName == RigVMTypeUtils::TypeName::Float ||  Variable.TypeName == RigVMTypeUtils::TypeName::Double))
			{
				const double Value = *(const double*)SrcPtr;
				if(Variable.TypeName == RigVMTypeUtils::TypeName::Float)
				{
					Variable.SetValue<float>((float)Value);
				}
				else
				{
					Variable.SetValue<double>(Value);
				}
			}
			else if (CastField<FIntProperty>(CallerProperty) != nullptr && Variable.TypeName == RigVMTypeUtils::TypeName::Int32)
			{
				const int32 Value = *(const int32*)SrcPtr;
				Variable.SetValue<int32>(Value);
			}
			else if (CastField<FNameProperty>(CallerProperty) != nullptr && Variable.TypeName == RigVMTypeUtils::TypeName::FName)
			{
				const FName Value = *(const FName*)SrcPtr;
				Variable.SetValue<FName>(Value);
			}
			else if (CastField<FNameProperty>(CallerProperty) != nullptr && Variable.TypeName == RigVMTypeUtils::TypeName::FString)
			{
				const FString Value = *(const FString*)SrcPtr;
				Variable.SetValue<FString>(Value);
			}
			else if (FStructProperty* StructProperty = CastField<FStructProperty>(CallerProperty))
			{
				if (StructProperty->Struct == Variable.TypeObject)
				{
					StructProperty->Struct->CopyScriptStruct(Variable.Memory, SrcPtr, 1);
				}
			}
			else if(FArrayProperty* ArrayProperty = CastField<FArrayProperty>(CallerProperty))
			{
				if(ensure(ArrayProperty->SameType(Variable.Property)))
				{
					ArrayProperty->CopyCompleteValue(Variable.Memory, SrcPtr);
				}
			}
			else if(FObjectProperty* ObjectProperty = CastField<FObjectProperty>(CallerProperty))
			{
				if(ensure(ObjectProperty->SameType(Variable.Property)))
				{
					ObjectProperty->CopyCompleteValue(Variable.Memory, SrcPtr);
				}
			}
			else if(FEnumProperty* EnumProperty = CastField<FEnumProperty>(CallerProperty))
			{
				if(ensure(EnumProperty->SameType(Variable.Property)))
				{
					EnumProperty->CopyCompleteValue(Variable.Memory, SrcPtr);
				}
			}
			else
			{
				ensureMsgf(false, TEXT("Property %s type %s not recognized"), *CallerProperty->GetName(), *CallerProperty->GetCPPType());
			}
		}
	}
}

#if WITH_EDITOR

void FAnimNode_ControlRig::HandleObjectsReinstanced_Impl(UObject* InSourceObject, UObject* InTargetObject, const TMap<UObject*, UObject*>& OldToNewInstanceMap)
{
	Super::HandleObjectsReinstanced_Impl(InSourceObject, InTargetObject, OldToNewInstanceMap);
	
	if(ControlRig)
	{
		ControlRig->OnInitialized_AnyThread().RemoveAll(this);
		ControlRig->OnInitialized_AnyThread().AddRaw(this, &FAnimNode_ControlRig::HandleOnInitialized_AnyThread);
	}
}

#endif