// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodes/UAFControlRigNode.h"

#include "AnimNextControlRigModule.h"
#include "AnimNextControlRigVariableProvider.h"
#include "BindableValue/UAFBindableTypes.h"
#include "ControlRigObjectBinding.h"
#include "ControlRigRuntimeAsset.h"
#include "Param/ParamType.h"
#include "UAFControlRigUtils.h"
#include "Graph/UAFSystemOutputComponent.h"
#include "RigVMRuntimeAsset.h"
#include "UAFAssetInstance.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodeCore/UAFAssetTraceInfo.h"
#include "UAF/AnimNodes/UAFNullPoseNode.h"

#if WITH_EDITOR
#include "ControlRigBlueprintLegacy.h" // to get the preview skeleton
#endif

#if WITH_EDITORONLY_DATA
#include "Containers/Ticker.h"
#endif

namespace UE::UAF
{
	namespace Private
	{
		static FAnimNextModuleInstance* GetModuleInstance(const FUAFAnimGraphUpdateContext& Context)
		{
			FUAFAssetInstance* RootAsset = Context.GetVariablesOwner();
			return RootAsset != nullptr ? RootAsset->GetRootInstance() : nullptr;
		}

		static bool IsControlRigLoaded(const FControlRigAssetStrongReference& ControlRigAssetReference)
		{
			if (UClass* BlueprintClass = ControlRigAssetReference.GetBlueprintClass())
			{
				if (BlueprintClass->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad))
				{
					return false;
				}
			}

			if (UControlRigRuntimeAsset* ControlRig = ControlRigAssetReference.GetControlRigAsset())
			{
				if (ControlRig->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad))
				{
					return false;
				}
			}

			// We are fully loaded or we don't have a valid reference
			return true;
		}

		static bool CanRefresh(const FControlRigAssetStrongReference& ControlRigAssetReference)
		{
			// We can refresh our data if we are on the game thread and our ControlRig is fully loaded
			return IsInGameThread() && IsControlRigLoaded(ControlRigAssetReference);
		}
	}

	FUAFControlRig::FUAFControlRig(FUAFAnimGraphUpdateContext& Context, const FUAFControlRigDesc& InNodeDesc)
		: FUAFAnimNode(Context)
		, NodeDesc(InNodeDesc)
	{
		InitializeAs<FUAFControlRig>(Context);

		if (const FUAFAnimNodeDesc* InputDesc = InNodeDesc.Input.Get().GetPtr())
		{
			AddChild(InputDesc->CreateInstance(Context));
		}
		else
		{
			AddChild(MakeAnimNode<FUAFNullPoseNode>(Context));
		}

#if WITH_EDITOR
		OnObjectsReinstancedHandle = ControlRig::FAnimNextControlRigModule::OnObjectsReinstanced.AddRaw(this, &FUAFControlRig::OnObjectsReinstanced);
#endif

		if (InNodeDesc.ControlRigReference.IsValid())
		{
			// Initialize our cache to the default values
			// Each node update, we'll only update values that are bound
			CachedInputs = InNodeDesc.InputDefaults;

			if (UObject* AnimContext = Context.GetHostObject())
			{
				USkeletalMeshComponent* OutputSkeletalMeshComponent = GetBindableObject(Context);

				if (UControlRig* ControlRig = CreateControlRig(AnimContext, OutputSkeletalMeshComponent, InNodeDesc.ControlRigReference))
				{
					InitializeExposedVariables();
					InitializeExposedControls();
					MapUAFVariablesToControlRig(Context);

					// Must run before AnimOp.Initialize triggers UControlRig::Initialize, which fires the construction event
					// (FRigUnit_HierarchyImportFromSkeleton reads OwnerComponent there).
					FAnimNextModuleInstance* ModuleInstance = Private::GetModuleInstance(Context);
					ControlRig::Utils::TryRegisterFallbackOwnerSkeleton(ControlRig, ModuleInstance, /*PreferredSkeleton*/ nullptr);
					ControlRig::Utils::TryRegisterOwnerWorldTransform(ControlRig, ModuleInstance);

					AnimOp.Initialize(InNodeDesc.ControlRigReference, ControlRig, InNodeDesc.Settings, &PropertyMappings);
					SetPostAnimOp(&AnimOp);

					InitializeControlRig(ControlRig);
				}
			}
		}
	}

	FUAFControlRig::~FUAFControlRig()
	{
#if WITH_EDITOR
		ControlRig::FAnimNextControlRigModule::OnObjectsReinstanced.Remove(OnObjectsReinstancedHandle);
#endif

		DestroyControlRig();
	}

	void FUAFControlRig::PreUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		// Trace the asset on the node so asset-based nodes consistently surface their "Asset" row in the
		// rewind debugger, and list it in the asset info track.
		UAF_TRACE_ANIM_VALUE(Context.GetDebugContext(), GetDebugInstanceId(), "Asset", FConstStructView::Make(FUAFAssetTraceInfo(NodeDesc.GetAsset())));
		UAF_TRACE_ASSETINFO(Context, GetDebugInstanceId(), NodeDesc.GetAsset(), Context.GetTotalWeight(), "Asset");

		if (bIsFirstUpdate)
		{
			AnimOp.RequestInit();
		}

#if WITH_EDITOR
		if (bRefreshBindableObject) // AnimNext full recompile Thaw function does not set a binding object
		{
			if (UControlRig* ControlRig = AnimOp.GetControlRig())
			{
				UObject* AnimContext = Context.GetHostObject();
				USkeletalMeshComponent* BindableObject = GetBindableObject(Context);
				bRefreshBindableObject = !SetBindableObject(ControlRig, AnimContext, BindableObject);
			}
		}

		if (bReinitializeControlRig)
		{
			PropertyMappings.Reset();
			InitializeExposedVariables();
			InitializeExposedControls();
			MapUAFVariablesToControlRig(Context);

			FAnimNextModuleInstance* ModuleInstance = Private::GetModuleInstance(Context);
			ControlRig::Utils::TryRegisterFallbackOwnerSkeleton(AnimOp.GetControlRig(), ModuleInstance, /*PreferredSkeleton*/ nullptr);
			ControlRig::Utils::TryRegisterOwnerWorldTransform(AnimOp.GetControlRig(), ModuleInstance);

			AnimOp.Initialize(NodeDesc.ControlRigReference, AnimOp.GetControlRig(), NodeDesc.Settings, &PropertyMappings);
			InitializeControlRig(AnimOp.GetControlRig());
			bReinitializeControlRig = false;
		}
#endif

		if (UControlRig* ControlRig = AnimOp.GetControlRig())
		{
#if WITH_EDITOR
			if (bRegenerateVariableMappings)
			{
				AnimOp.GetControlRigVariableMappings().InitializeCustomProperties(ControlRig, PropertyMappings);
				bRegenerateVariableMappings = false;
			}
#endif

			EvaluateInputBindings(Context);

			const float DeltaTime = Context.GetDeltaTime();
			ControlRig->SetDeltaTime(DeltaTime);

			AnimOp.GetControlRigVariableMappings().PropagateCustomInputProperties(ControlRig);

			// The transform is used by the task to "transform" the debug drawings inside Control Rig
#if UE_ENABLE_DEBUG_DRAWING
			if (const USkeletalMeshComponent* BindableObject = GetBindableObject(Context))
			{
				AnimOp.SetComponentTransform(BindableObject->GetComponentTransform());
			}
#endif
		}

		bIsFirstUpdate = false;
	}

	void FUAFControlRig::AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector)
	{
		FUAFControlRig* That = static_cast<FUAFControlRig*>(This);
		Collector.AddPropertyReferencesWithStructARO(FInstancedPropertyBag::StaticStruct(), &That->CachedInputs);
		Collector.AddPropertyReferencesWithStructARO(FUAFControlRigAnimOp::StaticStruct(), &That->AnimOp);
	}

	UControlRig* FUAFControlRig::CreateControlRig(UObject* AnimContext, USkeletalMeshComponent* BindableObject, const FControlRigAssetStrongReference& ControlRigAssetReference)
	{
		UControlRig* ControlRig = nullptr;
		if (ControlRigAssetReference.IsValid())
		{
			if (!ensureMsgf(Private::IsControlRigLoaded(ControlRigAssetReference), TEXT("Attempting to create a ControlRig instance from a reference that isn't fully loaded.")))
			{
				return nullptr;
			}

			bool bSuccess = false;
			// Let's make sure the GC isn't running when we try to create a new Control Rig 
			// or when setting the bindable object as GetDataSourceRegistry might create a new object
			{
				FGCScopeGuard GCGuard;
				ControlRig = ControlRigAssetReference.CreateInstance(AnimContext);
				ControlRig->AtomicallyClearInternalFlags(EInternalObjectFlags::Async);

				bSuccess = SetBindableObject(ControlRig, AnimContext, BindableObject);
			}

#if WITH_EDITOR
			bRefreshBindableObject = !bSuccess;
#endif
		}

		return ControlRig;
	}

	void FUAFControlRig::InitializeControlRig(UControlRig* ControlRig)
	{
		ControlRig->OnInitialized_AnyThread().RemoveAll(this);
		OnInitializedHandle = ControlRig->OnInitialized_AnyThread().AddRaw(this, &FUAFControlRig::HandleOnInitialized_AnyThread);
	}

	void FUAFControlRig::DestroyControlRig()
	{
		if (UControlRig* ControlRig = AnimOp.GetControlRig())
		{
			if (OnInitializedHandle.IsValid())
			{
				ControlRig->OnInitialized_AnyThread().Remove(OnInitializedHandle);
				OnInitializedHandle.Reset();
			}
			ControlRig->MarkAsGarbage();

			AnimOp.Reset();
		}
	}

	USkeletalMeshComponent* FUAFControlRig::GetBindableObject(const FUAFAnimGraphUpdateContext& Context)
	{
		if (FUAFAssetInstance* RootAsset = Context.GetVariablesOwner())
		{
			return RootAsset->GetOrAddComponent<FUAFSystemOutputComponent>().GetSkeletalMeshComponent();
		}

		return nullptr;
	}

	bool FUAFControlRig::SetBindableObject(TNonNullPtr<UControlRig> ControlRig, UObject* AnimContext, USkeletalMeshComponent* BindableObject)
	{
		if (ensure(AnimContext) && BindableObject)
		{
			ControlRig->SetObjectBinding(MakeShared<FControlRigObjectBinding>());

			UObject* ObjectToBind = BindableObject != nullptr ? BindableObject : FControlRigObjectBinding::GetBindableObject(AnimContext);
			check(ObjectToBind != nullptr);

			ControlRig->GetObjectBinding()->BindToObject(ObjectToBind);

			// register bindable object as data source (used for To World / From World transformations)
			ControlRig->GetDataSourceRegistry()->RegisterDataSource(UControlRig::OwnerComponent, ObjectToBind);

			return true;
		}

		return false;
	}

	void FUAFControlRig::HandleOnInitialized_AnyThread(URigVMHost*, const FName&)
	{
		AnimOp.OnControlRigInitialized();

#if WITH_EDITOR
		bRegenerateVariableMappings = true;	// required as FRigVMEditorModule::PreChange (UUSerStructs) recreates VM memory and requests a re-init, which recreates controls
#endif
	}

	void FUAFControlRig::InitializeExposedVariables()
	{
		if (NodeDesc.ControlRigReference.IsValid() && !NodeDesc.ExposedPropertyVariableNames.IsEmpty())
		{
			const TArray<FRigVMExternalVariable> PublicVariables = NodeDesc.ControlRigReference.GetExternalVariables();
			FStructView CachedInputsView = CachedInputs.GetMutableValue();

			for (const FName& VariableName : NodeDesc.ExposedPropertyVariableNames)
			{
				const FRigVMExternalVariable* Variable = PublicVariables.FindByPredicate([&VariableName](const FRigVMExternalVariable& In)
					{
						return In.GetName() == VariableName;
					});

				if (Variable != nullptr)
				{
					const FName VariablePropertyName = FInstancedPropertyBag::SanitizePropertyName(VariableName);
					if (const FPropertyBagPropertyDesc* PropertyDesc = CachedInputs.FindPropertyDescByName(VariablePropertyName))
					{
						uint8* CachedValue = CachedInputsView.GetMemory() + PropertyDesc->CachedProperty->GetOffset_ForInternal();
						PropertyMappings.AddVariable(Variable->GetName(), const_cast<uint8*>(Variable->GetMemory()), Variable->GetProperty(), CachedValue);
					}
				}
			}
		}
	}

	void FUAFControlRig::InitializeExposedControls()
	{
		if (NodeDesc.ControlRigReference.IsValid())
		{
			FStructView CachedInputsView = CachedInputs.GetMutableValue();

			const int32 NumExposedControls = NodeDesc.ExposedPropertyControlNames.Num();
			for (int32 ExposedControlIndex = 0; ExposedControlIndex < NumExposedControls; ++ExposedControlIndex)
			{
				const FName& ControlName = NodeDesc.ExposedPropertyControlNames[ExposedControlIndex];
				const FName ControlPropertyName = FInstancedPropertyBag::SanitizePropertyName(ControlName);

				if (const FPropertyBagPropertyDesc* PropertyDesc = CachedInputs.FindPropertyDescByName(ControlPropertyName))
				{
					const ERigControlType ControlType = NodeDesc.ExposedPropertyControlTypes[ExposedControlIndex];

					uint8* CachedValue = CachedInputsView.GetMemory() + PropertyDesc->CachedProperty->GetOffset_ForInternal();
					PropertyMappings.AddControl(ControlType, ControlName, nullptr, nullptr, CachedValue);
				}
			}
		}
	}

	void FUAFControlRig::MapUAFVariablesToControlRig(const FUAFAnimGraphUpdateContext& Context)
	{
		if (!NodeDesc.ControlRigReference.IsValid())
		{
			return;
		}

		FUAFAssetInstance* Variables = Context.GetVariablesOwner();

		if (const IRigVMRuntimeAssetInterface* ControlRigAsset = Cast<const IRigVMRuntimeAssetInterface>(NodeDesc.ControlRigReference.Get()))
		{
			// Todo: this is a copy so its slow
			// Ideally we can get the details of the control rig without a copy
			TArray<FRigVMExternalVariable> ControlRigVariables = const_cast<IRigVMRuntimeAssetInterface*>(ControlRigAsset)->GetExternalVariables();

			for (FRigVMExternalVariable& ControlRigVar : ControlRigVariables)
			{
				// Check that this property isn't already in the map
				if (PropertyMappings.GetMappings().ContainsByPredicate([&ControlRigVar](const FControlRigVariableMappings::FCustomPropertyData& Candidate)
					{
						return Candidate.TargetName == ControlRigVar.GetName();
					}))
				{
					// Mapping already exists, skip
					continue;
				}

				// Can happen if the rig has changed and hasn't been compiled
				if (ControlRigVar.GetMemory() == nullptr)
				{
					continue;
				}

				// Look up the variable in the uaf variable list
				FAnimNextVariableReference AnimNextReference = ControlRig::GetAnimNextVariableReferenceFromRigVMExternalVariable(ControlRigVar, ControlRigAsset);

				Variables->AccessVariableProperty(AnimNextReference, [this, &ControlRigVar](const FProperty* Property, TArrayView<uint8> Data)
					{
						// Verify types match
						if (ControlRigVar.GetProperty()->SameType(Property))
						{
							PropertyMappings.AddVariable(ControlRigVar.GetName(), ControlRigVar.GetMemory(), Property, Data.GetData());
						}
						else
						{
							UE_LOGF(LogAnimation, Error, "Control rig property type %ls does not match UAF property type %ls for variable %ls", *ControlRigVar.GetProperty()->GetClass()->GetName(), *Property->GetClass()->GetName(), *ControlRigVar.GetName().ToString());
						}
					});
			}
		}
	}

	using FResolveBindingFun = void (*)(const FUAFAnimGraphUpdateContext& Context, const FBindableValueBase& Binding, const FProperty* CachedProperty, uint8* CachedValue);

	static void ResolveBindableBool(const FUAFAnimGraphUpdateContext& Context, const FBindableValueBase& Binding, const FProperty* CachedProperty, uint8* CachedValue)
	{
		*reinterpret_cast<bool*>(CachedValue) = static_cast<const FBindableBool&>(Binding).GetValue(Context.GetVariablesOwner());
	}

	static void ResolveBindableFloat(const FUAFAnimGraphUpdateContext& Context, const FBindableValueBase& Binding, const FProperty* CachedProperty, uint8* CachedValue)
	{
		*reinterpret_cast<float*>(CachedValue) = static_cast<const FBindableFloat&>(Binding).GetValue(Context.GetVariablesOwner());
	}

	static void ResolveBindableDouble(const FUAFAnimGraphUpdateContext& Context, const FBindableValueBase& Binding, const FProperty* CachedProperty, uint8* CachedValue)
	{
		*reinterpret_cast<double*>(CachedValue) = static_cast<const FBindableDouble&>(Binding).GetValue(Context.GetVariablesOwner());
	}

	static void ResolveBindableInt32(const FUAFAnimGraphUpdateContext& Context, const FBindableValueBase& Binding, const FProperty* CachedProperty, uint8* CachedValue)
	{
		*reinterpret_cast<int32*>(CachedValue) = static_cast<const FBindableInt32&>(Binding).GetValue(Context.GetVariablesOwner());
	}

	static void ResolveBindableInt64(const FUAFAnimGraphUpdateContext& Context, const FBindableValueBase& Binding, const FProperty* CachedProperty, uint8* CachedValue)
	{
		*reinterpret_cast<int64*>(CachedValue) = static_cast<const FBindableInt64&>(Binding).GetValue(Context.GetVariablesOwner());
	}

	static void ResolveBindableByte(const FUAFAnimGraphUpdateContext& Context, const FBindableValueBase& Binding, const FProperty* CachedProperty, uint8* CachedValue)
	{
		*reinterpret_cast<uint8*>(CachedValue) = static_cast<const FBindableByte&>(Binding).GetValue(Context.GetVariablesOwner());
	}

	static void ResolveBindableName(const FUAFAnimGraphUpdateContext& Context, const FBindableValueBase& Binding, const FProperty* CachedProperty, uint8* CachedValue)
	{
		*reinterpret_cast<FName*>(CachedValue) = static_cast<const FBindableName&>(Binding).GetValue(Context.GetVariablesOwner());
	}

	static void ResolveBindableVector(const FUAFAnimGraphUpdateContext& Context, const FBindableValueBase& Binding, const FProperty* CachedProperty, uint8* CachedValue)
	{
		*reinterpret_cast<FVector*>(CachedValue) = static_cast<const FBindableVector&>(Binding).GetValue(Context.GetVariablesOwner());
	}

	static void ResolveBindableQuat(const FUAFAnimGraphUpdateContext& Context, const FBindableValueBase& Binding, const FProperty* CachedProperty, uint8* CachedValue)
	{
		*reinterpret_cast<FQuat*>(CachedValue) = static_cast<const FBindableQuat&>(Binding).GetValue(Context.GetVariablesOwner());
	}

	static void ResolveBindableTransform(const FUAFAnimGraphUpdateContext& Context, const FBindableValueBase& Binding, const FProperty* CachedProperty, uint8* CachedValue)
	{
		*reinterpret_cast<FTransform*>(CachedValue) = static_cast<const FBindableTransform&>(Binding).GetValue(Context.GetVariablesOwner());
	}

	static void ResolveBindableEnum(const FUAFAnimGraphUpdateContext& Context, const FBindableValueBase& Binding, const FProperty* CachedProperty, uint8* CachedValue)
	{
		const int32 Value = static_cast<const FBindableEnum&>(Binding).GetValue(Context.GetVariablesOwner());

		// Write at the cached entry's native underlying width — the bindable stores int32, but the
		// property bag creates enum entries at the enum's actual underlying type (often uint8).
		if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(CachedProperty))
		{
			EnumProperty->GetUnderlyingProperty()->SetIntPropertyValue(CachedValue, static_cast<int64>(Value));
		}
		else if (const FByteProperty* ByteProperty = CastField<FByteProperty>(CachedProperty))
		{
			ByteProperty->SetIntPropertyValue(CachedValue, static_cast<uint64>(Value));
		}
	}

	static void ResolveBindableStruct(const FUAFAnimGraphUpdateContext& Context, const FBindableValueBase& Binding, const FProperty* CachedProperty, uint8* CachedValue)
	{
		if (const FStructProperty* StructProperty = CastField<FStructProperty>(CachedProperty))
		{
			static_cast<const FBindableStruct&>(Binding).GetValueToMem(Context.GetVariablesOwner(), StructProperty->Struct, CachedValue);
		}
	}

	static void ResolveBindableObject(const FUAFAnimGraphUpdateContext& Context, const FBindableValueBase& Binding, const FProperty* CachedProperty, uint8* CachedValue)
	{
		if (const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(CachedProperty))
		{
			ObjectProperty->SetObjectPropertyValue(CachedValue, static_cast<const FBindableObject&>(Binding).GetValue(Context.GetVariablesOwner()));
		}
	}

	static TMap<UScriptStruct*, FResolveBindingFun> BuildResolverMap()
	{
		TMap<UScriptStruct*, FResolveBindingFun> BindingResolverMap;
		BindingResolverMap.Add(FBindableBool::StaticStruct(), &ResolveBindableBool);
		BindingResolverMap.Add(FBindableFloat::StaticStruct(), &ResolveBindableFloat);
		BindingResolverMap.Add(FBindableDouble::StaticStruct(), &ResolveBindableDouble);
		BindingResolverMap.Add(FBindableInt32::StaticStruct(), &ResolveBindableInt32);
		BindingResolverMap.Add(FBindableInt64::StaticStruct(), &ResolveBindableInt64);
		BindingResolverMap.Add(FBindableByte::StaticStruct(), &ResolveBindableByte);
		BindingResolverMap.Add(FBindableName::StaticStruct(), &ResolveBindableName);
		BindingResolverMap.Add(FBindableVector::StaticStruct(), &ResolveBindableVector);
		BindingResolverMap.Add(FBindableQuat::StaticStruct(), &ResolveBindableQuat);
		BindingResolverMap.Add(FBindableTransform::StaticStruct(), &ResolveBindableTransform);
		BindingResolverMap.Add(FBindableEnum::StaticStruct(), &ResolveBindableEnum);
		BindingResolverMap.Add(FBindableStruct::StaticStruct(), &ResolveBindableStruct);
		BindingResolverMap.Add(FBindableObject::StaticStruct(), &ResolveBindableObject);
		return BindingResolverMap;
	}

	void FUAFControlRig::EvaluateInputBindings(const FUAFAnimGraphUpdateContext& Context)
	{
		// Build once and cache
		static TMap<UScriptStruct*, FResolveBindingFun> BindingResolverMap = BuildResolverMap();

		// A rig that doesn't exposes public variables or controls leaves the bag empty
		const UPropertyBag* InputBag = NodeDesc.InputBindings.GetPropertyBagStruct();
		if (InputBag == nullptr)
		{
			return;
		}

		TConstArrayView<FPropertyBagPropertyDesc> InputProperties = InputBag->GetPropertyDescs();

		for (const FPropertyBagPropertyDesc& InputPropertyDesc : InputProperties)
		{
			TValueOrError<FBindableValueBase*, EPropertyBagResult> BindingStruct = NodeDesc.InputBindings.GetValueStruct<FBindableValueBase>(InputPropertyDesc);
			checkf(BindingStruct.HasValue(), TEXT("Failed to fetch bindable struct. [EPropertyBagResult: %d]"), (int32)BindingStruct.GetError());

			// Evaluate the binding only if a variable or function is bound
			// On the first frame we evaluate everything once to cache any constant value our binding might have if it isn't bound
			const FBindableValueBase* Binding = BindingStruct.GetValue();
			if (bIsFirstUpdate || Binding->HasBinding())
			{
				FStructView CachedInputsView = CachedInputs.GetMutableValue();
				const FPropertyBagPropertyDesc* CachedPropertyDesc = CachedInputs.FindPropertyDescByName(InputPropertyDesc.Name);
				checkf(CachedPropertyDesc != nullptr, TEXT("Failed to find matching cached input property: %s"), *InputPropertyDesc.Name.ToString());

				uint8* CachedValue = CachedInputsView.GetMemory() + CachedPropertyDesc->CachedProperty->GetOffset_ForInternal();

				// Skip when the bound struct type is missing.
				const UScriptStruct* BindingStructType = Cast<UScriptStruct>(InputPropertyDesc.ValueTypeObject);
				if(BindingStructType == nullptr)
				{
					continue;
				}
				const FResolveBindingFun Resolver = BindingResolverMap[BindingStructType];
				checkf(Resolver, TEXT("Unsupported binding type. Did you forget to add an entry in the resolver map?"));
				(*Resolver)(Context, *Binding, CachedPropertyDesc->CachedProperty, CachedValue);
			}
		}
	}

#if UAF_TRACE_ENABLED
	FString FUAFControlRig::GetDebugName() const
	{
		return "ControlRig";
	}

	UStruct* FUAFControlRig::GetDebugStruct() const
	{
		return FUAFControlRigDesc::StaticStruct();
	}
#endif

#if WITH_EDITOR
	void FUAFControlRig::OnObjectsReinstanced(const TMap<UObject*, UObject*>& OldToNewInstanceMap)
	{
		if (UControlRig* ControlRig = AnimOp.GetControlRig())
		{
			for (const TPair<UObject*, UObject*>& Pair : OldToNewInstanceMap)
			{
				const UObject* NewObject = Pair.Value;
				if ((NewObject == nullptr) || (NewObject->GetOuter() != ControlRig->GetOuter()) || (!NewObject->IsA<UControlRig>()))
				{
					continue;
				}

				if (NewObject->GetClass() == ControlRig->GetClass())
				{
					bRefreshBindableObject = true;
					bReinitializeControlRig = true;
					break;
				}
			}
		}
	}
#endif

	FUAFAnimNodePtr FUAFControlRigDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		return MakeAnimNode<FUAFControlRig>(Context, *this);
	}

	void* FUAFControlRigDesc::GetInterface(FUAFAnimNodeDescInterfaceId Id, FUAFAnimNodeDescVisitorStack& VisitorStack)
	{
		if (Id == IUAFAnimNodeDescHasAsset::InterfaceId)
		{
			return static_cast<IUAFAnimNodeDescHasAsset*>(this);
		}

		// This node wraps Input, so a search continues with the node Input generated
		Input.AddToVisitorStack(VisitorStack);

		return nullptr;
	}

	UObject* FUAFControlRigDesc::GetAsset() const
	{
		return ControlRigReference.GetBlueprintClass();
	}

	FName FUAFControlRigDesc::GetAssetPropertyName() const
	{
		// this is meant to hide this property (the asset is shown separately in the UI),
		// but doesn't work because this node has its own details customization, so this property is shown anyway.
		return GET_MEMBER_NAME_CHECKED(FUAFControlRigDesc, ControlRigReference);
	}

#if WITH_EDITOR
	USkeleton* FUAFControlRigDesc::GetPreviewSkeleton() const
	{
		USkeleton* PreviewSkeleton = Skeleton;

		if (PreviewSkeleton == nullptr && ControlRigReference.IsValid())
		{
			// If the user has not provided an explicit skeleton to use, 
			// as AnimNext does not have a preview skeleton, I get the one that was used to generate the rig
			// (note that this might to be valid for some constructions and the user might have to provide the skeleton)
			if (TScriptInterface<const IControlRigEditorAssetInterface> RigVMBlueprint = ControlRigReference.GetEditorAsset())
			{
				if (USkeletalMesh* SkeletalMesh = RigVMBlueprint->GetPreviewMesh())
				{
					PreviewSkeleton = SkeletalMesh->GetSkeleton();
				}
			}
		}

		return PreviewSkeleton;
	}
#endif

#if WITH_EDITORONLY_DATA
	namespace Private
	{
		// Binding info for some RigVM property, binding struct and type.
		struct FBindingTypeDesc
		{
			UScriptStruct* BindingType = nullptr;
			FAnimNextParamType ValueType;

			bool IsValid() const { return BindingType != nullptr; }
		};

		static FBindingTypeDesc FindBindingPropertyType(const FProperty* SourceProperty)
		{
			UScriptStruct* BindingType = nullptr;

			TMap<FString, UScriptStruct*> BindingTypeMap;
			BindingTypeMap.Add(TEXT("bool"), FBindableBool::StaticStruct());
			BindingTypeMap.Add(TEXT("float"), FBindableFloat::StaticStruct());
			BindingTypeMap.Add(TEXT("double"), FBindableDouble::StaticStruct());
			BindingTypeMap.Add(TEXT("int32"), FBindableInt32::StaticStruct());
			BindingTypeMap.Add(TEXT("int64"), FBindableInt64::StaticStruct());
			BindingTypeMap.Add(TEXT("byte"), FBindableByte::StaticStruct());
			BindingTypeMap.Add(TEXT("FName"), FBindableName::StaticStruct());
			BindingTypeMap.Add(TEXT("FVector"), FBindableVector::StaticStruct());
			BindingTypeMap.Add(TEXT("FQuat"), FBindableQuat::StaticStruct());
			BindingTypeMap.Add(TEXT("FTransform"), FBindableTransform::StaticStruct());

			const FString CPPType = SourceProperty->GetCPPType();
			if (UScriptStruct* const* DedicatedBindingType = BindingTypeMap.Find(CPPType))
			{
				BindingType = *DedicatedBindingType;
			}
			else if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(SourceProperty))
			{
				// FBindableEnum does not support greater than 32 bits
				if (EnumProperty->GetUnderlyingProperty()->GetElementSize() <= sizeof(int32))
				{
					BindingType = FBindableEnum::StaticStruct();
				}
			}
			else if (const FByteProperty* ByteProperty = CastField<FByteProperty>(SourceProperty))
			{
				if (ByteProperty->Enum != nullptr)
				{
					BindingType = FBindableEnum::StaticStruct();
				}
			}
			else if (CastField<FStructProperty>(SourceProperty) != nullptr)
			{
				BindingType = FBindableStruct::StaticStruct();
			}
			else if (const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(SourceProperty))
			{
				// FBindableObject picker doesn't support Class filtering yet, so exclude classes.
				if (!ObjectProperty->IsA<FClassProperty>() && ObjectProperty->PropertyClass != UClass::StaticClass())
				{
					BindingType = FBindableObject::StaticStruct();
				}
			}

			if (BindingType == nullptr)
			{
				// Binding type not supported
				return {};
			}

			return FBindingTypeDesc{ BindingType, FAnimNextParamType::FromProperty(SourceProperty) };
		}

		static bool IsBindingConstantModified(const UScriptStruct* BindingType, const FBindableValueBase& Binding, const FPropertyBagPropertyDesc& DefaultPropertyDesc, const uint8* DefaultValue)
		{
			if (BindingType == FBindableEnum::StaticStruct())
			{
				int64 DefaultIntValue = 0;
				if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(DefaultPropertyDesc.CachedProperty))
				{
					DefaultIntValue = EnumProperty->GetUnderlyingProperty()->GetSignedIntPropertyValue(DefaultValue);
				}
				else if (const FByteProperty* ByteProperty = CastField<FByteProperty>(DefaultPropertyDesc.CachedProperty))
				{
					DefaultIntValue = ByteProperty->GetSignedIntPropertyValue(DefaultValue);
				}
				return static_cast<const FBindableEnum&>(Binding).GetConstantValue() != static_cast<int32>(DefaultIntValue);
			}

			if (BindingType == FBindableStruct::StaticStruct())
			{
				const FInstancedStruct& ConstantValue = static_cast<const FBindableStruct&>(Binding).GetConstantValue();
				if (!ConstantValue.IsValid())
				{
					// An empty constant means the user never authored one
					return false;
				}

				const FStructProperty* DefaultProperty = CastField<FStructProperty>(DefaultPropertyDesc.CachedProperty);
				if (DefaultProperty == nullptr || ConstantValue.GetScriptStruct() != DefaultProperty->Struct)
				{
					return true;
				}
				return !DefaultProperty->Struct->CompareScriptStruct(ConstantValue.GetMemory(), DefaultValue, PPF_None);
			}

			if (const FProperty* ConstantProperty = BindingType->FindPropertyByName(FName("ConstantValue")))
			{
				const uint8* ConstantValue = reinterpret_cast<const uint8*>(&Binding) + ConstantProperty->GetOffset_ForInternal();
				return !ConstantProperty->Identical(DefaultValue, ConstantValue);
			}

			return false;
		}

		static UScriptStruct* FindBindingPropertyType(ERigControlType ControlType)
		{
			switch (ControlType)
			{
			case ERigControlType::Bool:					return FBindableBool::StaticStruct();
			case ERigControlType::Float:				return FBindableFloat::StaticStruct();
			case ERigControlType::Integer:				return FBindableInt32::StaticStruct();
			case ERigControlType::Vector2D:				return FBindableVector::StaticStruct();
			case ERigControlType::Position:				return FBindableVector::StaticStruct();
			case ERigControlType::Scale:				return FBindableVector::StaticStruct();
			//case ERigControlType::Rotator:			return FBindableBool::StaticStruct();
			case ERigControlType::Transform:			return FBindableTransform::StaticStruct();
			case ERigControlType::TransformNoScale:		return FBindableTransform::StaticStruct();
			case ERigControlType::EulerTransform:		return FBindableTransform::StaticStruct();
			case ERigControlType::ScaleFloat:			return FBindableFloat::StaticStruct();
			default:
				// Binding type not supported
				return nullptr;
			}
		}
	}

	void FUAFControlRigDesc::Refresh()
	{
		// Request a deferred refresh if we are unable to do so now
		if (!Private::CanRefresh(ControlRigReference))
		{
			DeferredRefresh.Request();
			return;
		}

		DeferredRefresh.Cancel();

		ExposedPropertyVariableNames.Empty();
		ExposedPropertyControlNames.Empty();
		ExposedPropertyControlTypes.Empty();

		if (!ControlRigReference.IsValid())
		{
			InputBindings.Reset();
			InputDefaults.Reset();
			return;
		}

		TArray<FPropertyBagPropertyDesc> BindingProperties;
		TArray<FPropertyBagPropertyDesc> ValueProperties;

		const TArray<FRigVMExternalVariable> ExternalVariables = ControlRigReference.GetExternalVariables();
		TSet<FName> NewBindings;

		// Add input variables
		for (const FRigVMExternalVariable& ExternalVariable : ExternalVariables)
		{
			if (!ExternalVariable.IsPublic())
			{
				continue;
			}

			if (ExternalVariable.IsReadOnly())
			{
				continue;
			}

			// A mutable public variable
			if (ExternalVariable.GetMemory() == nullptr)
			{
				// Ignore variables with no memory
				continue;
			}

			const Private::FBindingTypeDesc BindingTypeDesc = Private::FindBindingPropertyType(ExternalVariable.GetProperty());
			if (BindingTypeDesc.IsValid())
			{
				// This binding type is supported
				UScriptStruct* BindingType = BindingTypeDesc.BindingType;
				const FName ExternalVariableName = FInstancedPropertyBag::SanitizePropertyName(ExternalVariable.GetName());

				bool bIsNew = true;
				if (const FPropertyBagPropertyDesc* OldPropertyDesc = InputBindings.FindPropertyDescByName(ExternalVariableName))
				{
					if (OldPropertyDesc->ValueTypeObject == BindingType)
					{
						// This is an old property, retain it
						BindingProperties.Add(*OldPropertyDesc);
						bIsNew = false;

						TValueOrError<FBindableValueBase*, EPropertyBagResult> BindingStruct = InputBindings.GetValueStruct<FBindableValueBase>(*OldPropertyDesc);
						checkf(BindingStruct.HasValue(), TEXT("Failed to fetch bindable struct. [EPropertyBagResult: %d]"), (int32)BindingStruct.GetError());

						FBindableValueBase* Binding = BindingStruct.GetValue();

						// Refresh the underlying enum/struct/object type before judging the constant below.
						// If the internal type changed, don't mark as exposed as we will use the enum default value.
						bool bValueTypeChanged = false;
						UObject* NewValueTypeObject = const_cast<UObject*>(BindingTypeDesc.ValueType.GetValueTypeObject());
						if (BindingType == FBindableEnum::StaticStruct())
						{
							bValueTypeChanged = static_cast<FBindableEnum*>(Binding)->SetEnumClass(Cast<UEnum>(NewValueTypeObject));
						}
						else if (BindingType == FBindableStruct::StaticStruct())
						{
							bValueTypeChanged = static_cast<FBindableStruct*>(Binding)->SetStructClass(Cast<UScriptStruct>(NewValueTypeObject));
						}
						else if (BindingType == FBindableObject::StaticStruct())
						{
							bValueTypeChanged = static_cast<FBindableObject*>(Binding)->SetObjectClass(Cast<UClass>(NewValueTypeObject));
						}

						if (Binding->HasBinding())
						{
							// This binding is set, it'll override UAF variable mappings within the ControlRig
							ExposedPropertyVariableNames.Add(ExternalVariable.GetName());
						}
						else if (!bValueTypeChanged)
						{
							if (const FPropertyBagPropertyDesc* InputDefaultPropertyDesc = InputDefaults.FindPropertyDescByName(ExternalVariableName))
							{
								FConstStructView InputDefaultsView = InputDefaults.GetValue();
								const uint8* DefaultValue = InputDefaultsView.GetMemory() + InputDefaultPropertyDesc->CachedProperty->GetOffset_ForInternal();

								if (Private::IsBindingConstantModified(BindingType, *Binding, *InputDefaultPropertyDesc, DefaultValue))
								{
									// This binding constant value is set, it'll override UAF variable mappings within the ControlRig
									ExposedPropertyVariableNames.Add(ExternalVariable.GetName());
								}
							}
						}
					}
				}

				if (bIsNew)
				{
					BindingProperties.Add(FPropertyBagPropertyDesc(ExternalVariableName, EPropertyBagPropertyType::Struct, BindingType));
					NewBindings.Add(ExternalVariableName);
				}

				ValueProperties.Add(FPropertyBagPropertyDesc(ExternalVariableName, BindingTypeDesc.ValueType.GetValueType(), BindingTypeDesc.ValueType.GetValueTypeObject()));
			}
		}

		// Add controls
		const bool bForEdGraph = false;	// We need to use ExportText because we'll import it back

		FControlRigIOMapping::FRigControlsData RigControlsData;
		const TArray<FControlRigIOMapping::FControlsInfo>& Controls = RigControlsData.GetControls(ControlRigReference, GetPreviewSkeleton(), bForEdGraph);
		for (const FControlRigIOMapping::FControlsInfo& Control : Controls)
		{
			if (UScriptStruct* BindingType = Private::FindBindingPropertyType(Control.ControlType))
			{
				// This binding type is supported
				const FName ControlName = FInstancedPropertyBag::SanitizePropertyName(Control.Name);

				bool bIsNew = true;
				if (const FPropertyBagPropertyDesc* OldPropertyDesc = InputBindings.FindPropertyDescByName(ControlName))
				{
					if (OldPropertyDesc->ValueTypeObject == BindingType)
					{
						// This is an old property, retain it
						BindingProperties.Add(*OldPropertyDesc);
						bIsNew = false;

						TValueOrError<FBindableValueBase*, EPropertyBagResult> BindingStruct = InputBindings.GetValueStruct<FBindableValueBase>(*OldPropertyDesc);
						checkf(BindingStruct.HasValue(), TEXT("Failed to fetch bindable struct. [EPropertyBagResult: %d]"), (int32)BindingStruct.GetError());

						const FBindableValueBase* Binding = BindingStruct.GetValue();
						if (Binding->HasBinding())
						{
							// This binding is set
							ExposedPropertyControlNames.Add(Control.Name);
							ExposedPropertyControlTypes.Add(Control.ControlType);
						}
						else if (const FPropertyBagPropertyDesc* InputDefaultPropertyDesc = InputDefaults.FindPropertyDescByName(ControlName))
						{
							FConstStructView InputDefaultsView = InputDefaults.GetValue();
							const uint8* DefaultValue = InputDefaultsView.GetMemory() + InputDefaultPropertyDesc->CachedProperty->GetOffset_ForInternal();

							if (Private::IsBindingConstantModified(BindingType, *Binding, *InputDefaultPropertyDesc, DefaultValue))
							{
								// This binding constant value is set
								ExposedPropertyControlNames.Add(Control.Name);
								ExposedPropertyControlTypes.Add(Control.ControlType);
							}
						}
					}
				}

				// Controls only produce fixed-type bindables, UStruct / UEnum / UClass / etc is needed to resolve.
				const FBindableValueBase* BindableValueObject = nullptr;
				const FAnimNextParamType ControlValueType = FBindableValueBase::GetBindableValueType(BindingType, BindableValueObject);
				if (ControlValueType.IsValid())
				{
					if (bIsNew)
					{
						BindingProperties.Add(FPropertyBagPropertyDesc(ControlName, EPropertyBagPropertyType::Struct, BindingType));
						NewBindings.Add(ControlName);
					}

					ValueProperties.Add(FPropertyBagPropertyDesc(ControlName, ControlValueType.GetValueType(), ControlValueType.GetValueTypeObject()));
				}
			}
		}

		// Create a new property bag and copy over our old values
		FInstancedPropertyBag NewInputs;
		NewInputs.AddProperties(BindingProperties);

		InputBindings.MigrateToNewBagInstance(NewInputs);

		InputDefaults.Reset();
		InputDefaults.AddProperties(ValueProperties);

		// Initialize our default values
		// For external variables, we cannot retrieve their default value from ControlRig, for them, use the default value of their property type
		// For controls, we have their default value
		// The default value is used to detect when a binding is edited (above) and if the binding evaluation fails
		{
			FStructView InputBindingsView = InputBindings.GetMutableValue();
			FStructView InputValuesView = InputDefaults.GetMutableValue();

			for (const FRigVMExternalVariable& ExternalVariable : ExternalVariables)
			{
				if (!ExternalVariable.IsPublic())
				{
					continue;
				}

				if (ExternalVariable.IsReadOnly())
				{
					continue;
				}

				// A mutable public variable
				if (ExternalVariable.GetMemory() == nullptr)
				{
					// Ignore variables with no memory
					continue;
				}

				const FProperty* ExternalVariableProperty = ExternalVariable.GetProperty();
				const Private::FBindingTypeDesc BindingTypeDesc = Private::FindBindingPropertyType(ExternalVariableProperty);
				if (BindingTypeDesc.IsValid())
				{
					UScriptStruct* BindingType = BindingTypeDesc.BindingType;
					const FName ExternalVariableName = FInstancedPropertyBag::SanitizePropertyName(ExternalVariable.GetName());

					if (BindingType == FBindableEnum::StaticStruct() || BindingType == FBindableStruct::StaticStruct() || BindingType == FBindableObject::StaticStruct())
					{
						// Non primitive. ValueTypeObject refresh default value path.
						if (const FPropertyBagPropertyDesc* PropertyDesc = InputBindings.FindPropertyDescByName(ExternalVariableName))
						{
							UObject* ValueTypeObject = const_cast<UObject*>(BindingTypeDesc.ValueType.GetValueTypeObject());

							uint8* BindingValue = InputBindingsView.GetMemory() + PropertyDesc->CachedProperty->GetOffset_ForInternal();
							if (BindingType == FBindableEnum::StaticStruct())
							{
								reinterpret_cast<FBindableEnum*>(BindingValue)->SetEnumClass(Cast<UEnum>(ValueTypeObject));
							}
							else if (BindingType == FBindableStruct::StaticStruct())
							{
								reinterpret_cast<FBindableStruct*>(BindingValue)->SetStructClass(Cast<UScriptStruct>(ValueTypeObject));
							}
							else
							{
								reinterpret_cast<FBindableObject*>(BindingValue)->SetObjectClass(Cast<UClass>(ValueTypeObject));
							}
						}
					}
					else
					{
						// Primitive / POD. Refresh default value path.
						if (NewBindings.Contains(ExternalVariableName))
						{
							if (const FPropertyBagPropertyDesc* PropertyDesc = InputBindings.FindPropertyDescByName(ExternalVariableName))
							{
								uint8* BindingValue = InputBindingsView.GetMemory() + PropertyDesc->CachedProperty->GetOffset_ForInternal();
								if (const FProperty* ConstantProperty = BindingType->FindPropertyByName(FName("ConstantValue")))
								{
									uint8* ConstantValue = BindingValue + ConstantProperty->GetOffset_ForInternal();
									ExternalVariableProperty->InitializeValue(ConstantValue);
								}
							}
						}

						// Set the default value for cached properties
						if (const FPropertyBagPropertyDesc* PropertyDesc = InputDefaults.FindPropertyDescByName(ExternalVariableName))
						{
							uint8* InputValue = InputValuesView.GetMemory() + PropertyDesc->CachedProperty->GetOffset_ForInternal();
							ExternalVariableProperty->InitializeValue(InputValue);
						}
					}
				}
			}

			for (const FControlRigIOMapping::FControlsInfo& Control : Controls)
			{
				if (UScriptStruct* BindingType = Private::FindBindingPropertyType(Control.ControlType))
				{
					const FName ControlName = FInstancedPropertyBag::SanitizePropertyName(Control.Name);

					// Set the default value in our binding if its new
					if (NewBindings.Contains(ControlName))
					{
						if (const FPropertyBagPropertyDesc* PropertyDesc = InputBindings.FindPropertyDescByName(ControlName))
						{
							uint8* BindingValue = InputBindingsView.GetMemory() + PropertyDesc->CachedProperty->GetOffset_ForInternal();
							if (const FProperty* ConstantProperty = BindingType->FindPropertyByName(FName("ConstantValue")))
							{
								uint8* ConstantValue = BindingValue + ConstantProperty->GetOffset_ForInternal();
								ConstantProperty->ImportText_Direct(*Control.DefaultValue, ConstantValue, nullptr, PPF_None);
							}
						}
					}

					// Set the default value for cached properties
					if (const FPropertyBagPropertyDesc* PropertyDesc = InputDefaults.FindPropertyDescByName(ControlName))
					{
						uint8* InputValue = InputValuesView.GetMemory() + PropertyDesc->CachedProperty->GetOffset_ForInternal();
						PropertyDesc->CachedProperty->ImportText_Direct(*Control.DefaultValue, InputValue, nullptr, PPF_None);
					}
				}
			}
		}
	}
#endif

#if WITH_EDITORONLY_DATA
	FUAFControlRigDesc::FDeferredRefresh::FDeferredRefresh(const FDeferredRefresh& Other)
	{
		if (Other.IsPending())
		{
			Request();
		}
	}

	FUAFControlRigDesc::FDeferredRefresh::FDeferredRefresh(FDeferredRefresh&& Other)
	{
		if (Other.IsPending())
		{
			Request();
			Other.Cancel();
		}
	}

	FUAFControlRigDesc::FDeferredRefresh& FUAFControlRigDesc::FDeferredRefresh::operator=(const FDeferredRefresh& Other)
	{
		if (&Other != this)
		{
			if (Other.IsPending())
			{
				Request();
			}
			else
			{
				Cancel();
			}
		}

		return *this;
	}

	FUAFControlRigDesc::FDeferredRefresh& FUAFControlRigDesc::FDeferredRefresh::operator=(FDeferredRefresh&& Other)
	{
		if (&Other != this)
		{
			if (Other.IsPending())
			{
				Request();
				Other.Cancel();
			}
			else
			{
				Cancel();
			}
		}

		return *this;
	}

	FUAFControlRigDesc::FDeferredRefresh::~FDeferredRefresh()
	{
		Cancel();
	}

	bool FUAFControlRigDesc::FDeferredRefresh::IsPending() const
	{
		return TickerHandle.IsValid();
	}

	void FUAFControlRigDesc::FDeferredRefresh::Request()
	{
		if (IsPending())
		{
			return;	// Already pending
		}

		TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FDeferredRefresh::Tick));
	}

	void FUAFControlRigDesc::FDeferredRefresh::Cancel()
	{
		if (TickerHandle.IsValid())
		{
			// Blocks until the refresh returns if it is executing on another thread, which is what lets
			// the destructor guarantee the ticker can never reach a destroyed desc
			FTSTicker::RemoveTicker(TickerHandle);
			TickerHandle.Reset();
		}
	}

	FUAFControlRigDesc& FUAFControlRigDesc::FDeferredRefresh::GetOwner()
	{
		static constexpr SIZE_T OwnerOffset = STRUCT_OFFSET(FUAFControlRigDesc, DeferredRefresh);
		return *reinterpret_cast<FUAFControlRigDesc*>(reinterpret_cast<uint8*>(this) - OwnerOffset);
	}

	bool FUAFControlRigDesc::FDeferredRefresh::Tick(float DeltaTime)
	{
		check(IsInGameThread());

		FUAFControlRigDesc& Owner = GetOwner();
		if (Private::CanRefresh(Owner.ControlRigReference))
		{
			Owner.Refresh();

			// We refreshed, we are done
			return false;
		}

		// Not yet fully loaded, try again next frame
		return true;
	}

	void FUAFControlRigDesc::ConditionalRefresh()
	{
		check(IsInGameThread());

		if (DeferredRefresh.IsPending())
		{
			Refresh();
		}
	}

	void FUAFControlRigDesc::PostSerialize(const FArchive& Ar)
	{
		if (Ar.IsLoading())
		{
			Refresh();
		}
	}

	bool FUAFControlRigDesc::ImportTextItem(const TCHAR*& Buffer, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText)
	{
		// We provide a custom import text in order to be able to refresh our cached data.
		// We disable custom native overrides and call into the default impl.
		const bool bAllowNativeOverride = false;
		const TCHAR* Result = StaticStruct()->ImportText(Buffer, this, Parent, PortFlags, ErrorText, StaticStruct()->GetName(), bAllowNativeOverride);

		Refresh();

		return Result != nullptr;
	}
#endif
}
