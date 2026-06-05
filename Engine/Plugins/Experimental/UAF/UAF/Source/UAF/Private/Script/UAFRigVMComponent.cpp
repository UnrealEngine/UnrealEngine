// Copyright Epic Games, Inc. All Rights Reserved.

#include "Script/UAFRigVMComponent.h"

#include "AnimNextExecuteContext.h"
#include "AnimNextFunctionReference.h"
#include "AnimNextRigVMAsset.h"
#include "AnimNextRigVMFunctionData.h"
#include "UAFAssetInstance.h"
#include "Module/AnimNextModuleInstance.h"
#include "Module/RigUnit_AnimNextModuleEvents.h"
#include "Module/UAFMeshTransformComponent.h"
#include "Module/UAFModuleInstanceComponent.h"
#include "Variables/UAFInstanceVariableContainer.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFRigVMComponent)

void FUAFRigVMComponent::InitEntry(FUAFRigVMEntry& OutEntry, const UUAFRigVMAsset* InAsset, TConstArrayView<TSharedRef<FUAFInstanceVariableContainer>> InContainers, int32 InExpectedExternalVariableCount)
{
	OutEntry.VM = InAsset->RigVM;
	if (OutEntry.VM == nullptr)
	{
		UE_LOGF(LogAnimation, Warning, "FUAFRigVMComponent::InitEntry: VM is not valid.");
		return;
	}

	OutEntry.ExtendedExecuteContext = InAsset->GetRigVMExtendedExecuteContext();

	const TArray<FRigVMExternalVariableDef>& ExternalVariableDefs = OutEntry.VM->GetExternalVariableDefs();
	const int32 NumExternalVariables = ExternalVariableDefs.Num();

	if (!ensure(InExpectedExternalVariableCount == NumExternalVariables))
	{
		UE_LOGF(LogAnimation, Warning, "FUAFRigVMComponent::InitEntry: external variable count mismatch (expected %d, got %d).", InExpectedExternalVariableCount, NumExternalVariables);
		return;
	}

	if (NumExternalVariables > 0)
	{
		TArray<FRigVMExternalVariableRuntimeData> ExternalVariableRuntimeData;
		ExternalVariableRuntimeData.Reserve(NumExternalVariables);
		int32 CurrentBaseIndex = 0;
		for (const TSharedRef<FUAFInstanceVariableContainer>& Container : InContainers)
		{
			TConstArrayView<FRigVMExternalVariableDef> DefsForSet(ExternalVariableDefs.GetData() + CurrentBaseIndex, Container->NumVariables);
			Container->GetRigVMMemoryForVariables(DefsForSet, ExternalVariableRuntimeData);
			CurrentBaseIndex += Container->NumVariables;
		}
		OutEntry.ExtendedExecuteContext.ExternalVariableRuntimeData = MoveTemp(ExternalVariableRuntimeData);
	}

	OutEntry.VM->InitializeInstance(OutEntry.ExtendedExecuteContext);
	OutEntry.ExtendedExecuteContext.SetVM(OutEntry.VM);
}

void FUAFRigVMComponent::OnBindToInstance()
{
	FUAFAssetInstance& AssetInstance = GetAssetInstance();
	const UUAFRigVMAsset* Asset = AssetInstance.GetAsset<UUAFRigVMAsset>();

	TArray<TSharedRef<FUAFInstanceVariableContainer>, TInlineAllocator<4>> Pinned;
	Pinned.Reserve(AssetInstance.Variables.InternalSharedVariableContainers.Num());
	for (const TWeakPtr<FUAFInstanceVariableContainer>& WeakContainer : AssetInstance.Variables.InternalSharedVariableContainers)
	{
		TSharedPtr<FUAFInstanceVariableContainer> PinnedContainer = WeakContainer.Pin();
		if (!PinnedContainer.IsValid())
		{
			UE_LOGF(LogAnimation, Error, "FUAFRigVMComponent::OnBindToInstance: invalid shared-variable container on '%ls' — aborting init to avoid partial-populate", *(Asset ? Asset->GetFName().ToString() : FString(TEXT("(null asset)"))));
			return;
		}
		Pinned.Add(PinnedContainer.ToSharedRef());
	}

	InitEntry(InstanceAssetEntry, Asset, Pinned, AssetInstance.Variables.NumInternalVariables);

#if DO_CHECK
	bIsInitialized = true;
#endif
}

bool FUAFRigVMComponent::CallFunction(const UE::UAF::FFunctionCall& InCall)
{
#if DO_CHECK
	if (!ensure(bIsInitialized))
	{
		return false;
	}
#endif
	if (InstanceAssetEntry.VM == nullptr)
	{
		UE_LOGF(LogAnimation, Error, "FUAFRigVMComponent::CallFunction: instance asset entry not initialized (VM is null) — dispatch '%ls' rejected", *InCall.Function.GetDebugName());
		return false;
	}

	const UObject* FunctionOwnerAsset = InCall.Function.GetObject();
	FUAFAssetInstance& AssetInstance = GetAssetInstance();

	// Walk our host chain for the instance hosting the function.
	FUAFAssetInstance* TargetInstance = &AssetInstance;
	if (FunctionOwnerAsset)
	{
		while (TargetInstance && TargetInstance->GetAsset<UUAFRigVMAsset>() != FunctionOwnerAsset)
		{
			TargetInstance = TargetInstance->GetHost();
		}
	}

	UUAFRigVMAsset* TargetAsset = nullptr;
	FRigVMExtendedExecuteContext* TargetContext = nullptr;

	if (TargetInstance == &AssetInstance)
	{
		// Same instance: use this component's entry directly.
		TargetAsset = const_cast<UUAFRigVMAsset*>(AssetInstance.GetAsset<UUAFRigVMAsset>());
		TargetContext = &InstanceAssetEntry.ExtendedExecuteContext;
	}
	else if (TargetInstance)
	{
		TargetAsset = const_cast<UUAFRigVMAsset*>(TargetInstance->GetAsset<UUAFRigVMAsset>());
		if (FUAFRigVMComponent* TargetComponent = TargetInstance->TryGetComponent<FUAFRigVMComponent>())
		{
			TargetContext = &TargetComponent->GetExtendedExecuteContext();
		}
	}
	else if (FunctionOwnerAsset)
	{
		// Fallback: walk our host chain for an instance that references the function's owning asset via its shared-variable map.
		for (FUAFAssetInstance* CurrentHostInstance = &AssetInstance; CurrentHostInstance != nullptr; CurrentHostInstance = CurrentHostInstance->GetHost())
		{
			if (!CurrentHostInstance->Variables.AllSharedVariableContainersMap.Contains(FunctionOwnerAsset))
			{
				continue;
			}

			FUAFRigVMComponent& AncestorComponent = CurrentHostInstance->GetOrAddComponent<FUAFRigVMComponent>();
			if (FUAFRigVMEntry* Entry = AncestorComponent.GetOrCreateReferencedAssetEntry(FunctionOwnerAsset, AssetInstance))
			{
				TargetAsset = const_cast<UUAFRigVMAsset*>(Cast<UUAFRigVMAsset>(FunctionOwnerAsset));
				TargetContext = &Entry->ExtendedExecuteContext;
			}

			break;
		}
	}

	if (TargetAsset == nullptr || TargetContext == nullptr)
	{
		UE_LOGF(LogAnimation, Warning, "FUAFRigVMComponent::CallFunction: failed to resolve target for function '%ls'.", *InCall.Function.GetDebugName());
		return false;
	}

	// TODO: cache the resolved (TargetAsset, TargetContext, Function) by FunctionReference (thread_local or per-component) to short-circuit subsequent calls.
	const FAnimNextRigVMFunctionData* Function = FindFunctionData(*TargetAsset, InCall.Function);
	if (Function == nullptr)
	{
		UE_LOGF(LogAnimation, Warning, "FUAFRigVMComponent::CallFunction: function '%ls' not found on asset '%ls'.", *InCall.Function.GetDebugName(), *TargetAsset->GetFName().ToString());
		return false;
	}

	// Cross-VM dispatch: propagate frame-level state (delta time, owning object, draw interface) into the target VM's context so its functions see matching state. Same-VM is a no-op.
	FAnimNextExecuteContext& HostCtx = InstanceAssetEntry.ExtendedExecuteContext.GetPublicDataSafe<FAnimNextExecuteContext>();
	FAnimNextExecuteContext& TargetCtx = TargetContext->GetPublicDataSafe<FAnimNextExecuteContext>();
	const float DeltaTime = HostCtx.GetDeltaTime<float>();
	if (TargetContext != &InstanceAssetEntry.ExtendedExecuteContext)
	{
		TargetCtx.SetDeltaTime(DeltaTime);
		if (FAnimNextModuleInstance* ModuleInstance = AssetInstance.GetRootInstance())
		{
			TargetCtx.SetOwningObject(ModuleInstance->GetObject());
#if UE_ENABLE_DEBUG_DRAWING
			TargetCtx.SetDrawInterface(ModuleInstance->GetDebugDrawInterface());
#endif
		}
	}

	// Inject base context data so called RigUnits can read GetContextData<FUAFAssetContextData>().
	FUAFAssetContextData ContextData(AssetInstance, Function->EventName, DeltaTime);
	UE::UAF::FScopedExecuteContextData ContextDataScope(TargetCtx, ContextData);

	return CallFunctionOnAsset(*Function, *TargetAsset, *TargetContext, InCall);
}

bool FUAFRigVMComponent::CallFunctionOnAsset(const FAnimNextRigVMFunctionData& Function, UUAFRigVMAsset& InTargetAsset, FRigVMExtendedExecuteContext& InTargetContext, const UE::UAF::FFunctionCall& InCall)
{
	// Fire-and-forget call (no inputs nor outputs)
	const bool bIsVoid = InCall.Inputs.IsEmpty() && InCall.Outputs.IsEmpty();
	
	// Single return (output) value (current bindable type function bindings) 
	const bool bIsSingleDefaultOutput = InCall.Inputs.IsEmpty() && InCall.Outputs.Num() == 1 && InCall.Outputs[0].Name.IsNone();
	
	// Otherwise rely on name-based argument matching
	const bool bIsNameBased = !bIsVoid && !bIsSingleDefaultOutput;
	
	URigVM* VM = InTargetAsset.RigVM;
	const TArray<FRigVMExternalVariableDef>& ExternalVariableDefs = VM->GetExternalVariableDefs();
	const TArray<FRigVMExternalVariableRuntimeData>& ExternalVariableRuntimeData = InTargetContext.ExternalVariableRuntimeData;

	if (bIsNameBased)
	{
		for (const UE::UAF::FFunctionArg& InputArgument : InCall.Inputs)
		{
			// Retrieve index using provided argument name
			const FArgumentIndexAndDirection ArgumentIndexAndDirection = Function.ArgumentIndexAndDirection(InputArgument.Name);
			if (!ArgumentIndexAndDirection.IsInput())
			{
				UE_LOGF(LogAnimation, Error, "FUAFRigVMComponent::CallFunctionOnAsset: '%ls.%ls' passed as input but function declares it as output", *Function.Name.ToString(), *InputArgument.Name.ToString());
				return false;
			}
			const int32 ExternalVariableIndex = ArgumentIndexAndDirection.GetIndex();
			if (!ExternalVariableDefs.IsValidIndex(ExternalVariableIndex) || !ExternalVariableRuntimeData.IsValidIndex(ExternalVariableIndex))
			{
				UE_LOGF(LogAnimation, Error, "FUAFRigVMComponent::CallFunctionOnAsset: stale external-variable index %d for '%ls.%ls'", ExternalVariableIndex, *Function.Name.ToString(), *InputArgument.Name.ToString());
				return false;
			}
			const FProperty* DestProp = ExternalVariableDefs[ExternalVariableIndex].GetProperty();
			void* DestMem = ExternalVariableRuntimeData[ExternalVariableIndex].Memory;

			if (!CopyInputArgument(InputArgument, DestProp, DestMem))
			{
				UE_LOGF(LogAnimation, Error, "FUAFRigVMComponent::CallFunctionOnAsset: input copy-in failed for '%ls.%ls'", *Function.Name.ToString(), *InputArgument.Name.ToString());
				return false;
			}
		}
	}

	// Guard the public context data to support re-entrant calls (e.g. when GetValue is called
	// from an anim node during an ongoing VM execution). Matches the InvokeEntry opcode pattern.
	FRigVMExecuteContext& ContextPublicData = InTargetContext.GetPublicData<>();
	TGuardValue<FRigVMExecuteContext> PublicDataGuard(ContextPublicData, ContextPublicData);

	VM->ExecuteVM(InTargetContext, Function.EventName);

	if (bIsSingleDefaultOutput)
	{
		if (Function.NumberOfArguments() != 1 || !Function.ArgumentIndexAndDirection(0).IsOutput())
		{
			UE_LOGF(LogAnimation, Error, "FUAFRigVMComponent::CallFunctionOnAsset: single-output dispatch into '%ls' expects exactly one output arg", *Function.Name.ToString());
			return false;
		}
		const int32 ExternalVariableIndex = Function.ArgumentIndexAndDirection(0).GetIndex();
		if (!ExternalVariableDefs.IsValidIndex(ExternalVariableIndex) || !ExternalVariableRuntimeData.IsValidIndex(ExternalVariableIndex))
		{
			UE_LOGF(LogAnimation, Error, "FUAFRigVMComponent::CallFunctionOnAsset: stale external-variable index %d for single-output dispatch into '%ls'", ExternalVariableIndex, *Function.Name.ToString());
			return false;
		}
		const FProperty* SrcProp = ExternalVariableDefs[ExternalVariableIndex].GetProperty();
		const void* SrcMem = ExternalVariableRuntimeData[ExternalVariableIndex].Memory;
		if (!CopyOutputArgument(InCall.Outputs[0], SrcProp, SrcMem))
		{
			UE_LOGF(LogAnimation, Error, "FUAFRigVMComponent::CallFunctionOnAsset: single-output copy-out failed for '%ls'", *Function.Name.ToString());
			return false;
		}
	}
	else if (bIsNameBased)
	{
		for (const UE::UAF::FFunctionArg& OutputArgument : InCall.Outputs)
		{
			const FArgumentIndexAndDirection ArgumentIndexAndDirection = Function.ArgumentIndexAndDirection(OutputArgument.Name);
			if (!ArgumentIndexAndDirection.IsOutput())
			{
				UE_LOGF(LogAnimation, Error, "FUAFRigVMComponent::CallFunctionOnAsset: '%ls.%ls' passed as output but function declares it as input", *Function.Name.ToString(), *OutputArgument.Name.ToString());
				return false;
			}
			const int32 ExternalVariableIndex = ArgumentIndexAndDirection.GetIndex();
			if (!ExternalVariableDefs.IsValidIndex(ExternalVariableIndex) || !ExternalVariableRuntimeData.IsValidIndex(ExternalVariableIndex))
			{
				UE_LOGF(LogAnimation, Error, "FUAFRigVMComponent::CallFunctionOnAsset: stale external-variable index %d for '%ls.%ls'", ExternalVariableIndex, *Function.Name.ToString(), *OutputArgument.Name.ToString());
				return false;
			}
			const FProperty* SrcProp = ExternalVariableDefs[ExternalVariableIndex].GetProperty();
			const void* SrcMem = ExternalVariableRuntimeData[ExternalVariableIndex].Memory;
			if (!CopyOutputArgument(OutputArgument, SrcProp, SrcMem))
			{
				UE_LOGF(LogAnimation, Error, "FUAFRigVMComponent::CallFunctionOnAsset: output copy-out failed for '%ls.%ls'", *Function.Name.ToString(), *OutputArgument.Name.ToString());
				return false;
			}
		}
	}

	return true;
}

bool FUAFRigVMComponent::CopyArgumentCoerced(const FProperty* SrcProp, const void* SrcMem, int32 SrcSize, const FProperty* DstProp, void* DstMem, int32 DstSize)
{
	// Direct copy in case of matching property types
	if (SrcProp != nullptr && DstProp != nullptr && SrcProp->SameType(DstProp))
	{
		SrcProp->CopyCompleteValue(DstMem, SrcMem);
		return true;
	}

	// Helper to retrieve base (or enum-backing numeric property)
	auto AsUnderlyingNumeric = [](const FProperty* Property) -> const FNumericProperty*
	{
		const FNumericProperty* ReturnProperty = nullptr;
		if (const FNumericProperty* NumericProperty = CastField<FNumericProperty>(Property))
		{
			ReturnProperty = NumericProperty;
		}
		else if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(Property))
		{
			ReturnProperty = EnumProperty->GetUnderlyingProperty(); 
		}

		return ReturnProperty;
	};

	// Numeric coercion — float<->double and any int width / signedness / enum, via typed get/set on each side.
	if (const FNumericProperty* SrcNum = AsUnderlyingNumeric(SrcProp))
	{
		if (const FNumericProperty* DstNum = AsUnderlyingNumeric(DstProp))
		{
			if (SrcNum->IsFloatingPoint() && DstNum->IsFloatingPoint())
			{
				const double Value = SrcNum->GetFloatingPointPropertyValue(SrcMem);
				DstNum->SetFloatingPointPropertyValue(DstMem, Value);
				return true;
			}
			if (SrcNum->IsInteger() && DstNum->IsInteger())
			{
				const int64 Value = SrcNum->GetSignedIntPropertyValue(SrcMem);
				DstNum->SetIntPropertyValue(DstMem, Value);
				return true;
			}
		}
	}

	// Matching type size (partially unsafe, as types might differ)
	if (DstSize > 0 && DstSize == SrcSize)
	{
		FMemory::Memcpy(DstMem, SrcMem, SrcSize);
		return true;
	}

	UE_LOGF(LogAnimation, Warning, "FUAFRigVMComponent::CopyArgumentCoerced: type/size mismatch (src %ls %d bytes, dst %ls %d bytes).",
		SrcProp ? *SrcProp->GetClass()->GetName() : TEXT("(raw)"), SrcSize,
		DstProp ? *DstProp->GetClass()->GetName() : TEXT("(raw)"), DstSize);
	return false;
}

bool FUAFRigVMComponent::CopyInputArgument(const UE::UAF::FFunctionArg& InputArg, const FProperty* ArgProperty, void* ArgMemory)
{
	return CopyArgumentCoerced(InputArg.Property, InputArg.Memory, InputArg.Size, ArgProperty, ArgMemory, ArgProperty ? ArgProperty->GetElementSize() : 0);
}

bool FUAFRigVMComponent::CopyOutputArgument(const UE::UAF::FFunctionArg& OutputArg, const FProperty* ArgProperty, const void* ArgMemory)
{
	return CopyArgumentCoerced(ArgProperty, ArgMemory, ArgProperty ? ArgProperty->GetElementSize() : 0, OutputArg.Property, OutputArg.Memory, OutputArg.Size);
}

const FAnimNextRigVMFunctionData* FUAFRigVMComponent::FindFunctionData(const UUAFRigVMAsset& Asset, const FAnimNextFunctionReference& Ref)
{
	const FGuid& Guid = Ref.GetFunctionGuid();
	if (Guid.IsValid())
	{
		for (const FAnimNextRigVMFunctionData& Function : Asset.FunctionData)
		{
			if (Function.FunctionGuid == Guid)
			{
				return &Function;
			}
		}
	}
#if WITH_EDITORONLY_DATA
	const FName EventName = Ref.GetEventName();
	if (!EventName.IsNone())
	{
		for (const FAnimNextRigVMFunctionData& Function : Asset.FunctionData)
		{
			if (Function.EventName == EventName)
			{
				return &Function;
			}
		}
	}
#endif
	return nullptr;
}

FUAFRigVMEntry* FUAFRigVMComponent::GetOrCreateReferencedAssetEntry(const UObject* InReferencedAsset, const FUAFAssetInstance& InCallingInstance)
{
	if (const int32* ExistingIdx = ReferencedAssetEntryIndexByAsset.Find(InReferencedAsset))
	{
		FUAFRigVMEntry* ExistingEntry = ReferencedAssetEntries[*ExistingIdx].Get();
		check(ExistingEntry && ExistingEntry->VM && ExistingEntry->ExtendedExecuteContext.VMHash == ExistingEntry->VM->GetVMHash());
		return ExistingEntry;
	}

	const UUAFRigVMAsset* Asset = Cast<UUAFRigVMAsset>(InReferencedAsset);
	if (Asset == nullptr || Asset->RigVM == nullptr || Asset->FunctionData.Num() == 0)
	{
		return nullptr;
	}

	// Check the caller's host chain for a variable-container containing variable data for the provided asset. (see FUAFInstanceVariableData::AddVariablesContainerForAsset)
	auto FindContainerForAsset = [&InCallingInstance](const UUAFRigVMAsset* Target) -> TSharedPtr<FUAFInstanceVariableContainer>
	{
		for (const FUAFAssetInstance* Current = &InCallingInstance; Current != nullptr; Current = Current->GetHost())
		{
			if (const int32* Idx = Current->Variables.AllSharedVariableContainersMap.Find(Target))
			{
				if (Current->Variables.AllSharedVariableContainers.IsValidIndex(*Idx))
				{
					if (TSharedPtr<FUAFInstanceVariableContainer> Pinned = Current->Variables.AllSharedVariableContainers[*Idx].Pin())
					{
						return Pinned;
					}
				}
			}
		}
		return nullptr;
	};

	TArray<TSharedRef<FUAFInstanceVariableContainer>, TInlineAllocator<4>> AllContainers;
	int32 TotalNumVariables = 0;

	// Find variable container with variables for function-owning asset
	TSharedPtr<FUAFInstanceVariableContainer> SelfContainer = FindContainerForAsset(Asset);
	if (!SelfContainer.IsValid())
	{
		UE_LOGF(LogAnimation, Warning, "Cross-VM dispatch into '%ls' rejected: target asset's own variable container not reachable from caller's host chain.", *Asset->GetFName().ToString());
		return nullptr;
	}
	AllContainers.Add(SelfContainer.ToSharedRef());
	TotalNumVariables += SelfContainer->NumVariables;

	// Find variable container with variables for each asset referenced _by the function-owning asset_ (required for, potential, cross asset variable references within function graph)
	for (const UUAFRigVMAsset* Ref : Asset->GetReferencedVariableAssets())
	{
		TSharedPtr<FUAFInstanceVariableContainer> RefContainer = FindContainerForAsset(Ref);
		if (!RefContainer.IsValid())
		{
			UE_LOGF(LogAnimation, Warning, "Cross-VM dispatch into '%ls' rejected: transitively-referenced asset '%ls' has no container reachable from caller's host chain. Add '%ls' as a shared-variable reference somewhere in the chain.", *Asset->GetFName().ToString(), *Ref->GetFName().ToString(), *Ref->GetFName().ToString());
			return nullptr;
		}
		AllContainers.Add(RefContainer.ToSharedRef());
		TotalNumVariables += RefContainer->NumVariables;
	}

	const int32 NumExternalVariables = Asset->RigVM->GetExternalVariableDefs().Num();
	if (TotalNumVariables != NumExternalVariables)
	{
		UE_LOGF(LogAnimation, Warning, "Cross-VM dispatch into '%ls' rejected: assembled container variable count (%d) does not match asset's external variable count (%d).", *Asset->GetFName().ToString(), TotalNumVariables, NumExternalVariables);
		return nullptr;
	}

	TSharedPtr<FUAFRigVMEntry> NewEntry = MakeShared<FUAFRigVMEntry>();
	InitEntry(*NewEntry, Asset, MakeArrayView(AllContainers), TotalNumVariables);

	FUAFRigVMEntry* RawPtr = NewEntry.Get();
	const int32 NewIndex = ReferencedAssetEntries.Add(MoveTemp(NewEntry));
	ReferencedAssetEntryIndexByAsset.Add(InReferencedAsset, NewIndex);
	return RawPtr;
}

void FUAFRigVMComponent::AddStructReferencedObjects(FReferenceCollector& Collector) const
{
	for (const TSharedPtr<FUAFRigVMEntry>& Entry : ReferencedAssetEntries)
	{
		if (Entry.IsValid())
		{
			Collector.AddPropertyReferences(FUAFRigVMEntry::StaticStruct(), Entry.Get());
		}
	}
}

void FUAFRigVMComponent::StaticCallEvent(TStructView<FUAFScriptComponent> InScriptComponent, TConstStructView<FUAFScriptContextData> InContextData)
{
	FUAFRigVMComponent& This = InScriptComponent.Get<FUAFRigVMComponent>();
#if DO_CHECK
	if (!ensure(This.bIsInitialized))
	{
		return;
	}
#endif

	FUAFRigVMEntry& Entry = This.InstanceAssetEntry;

	if (Entry.VM == nullptr)
	{
		UE_LOGF(LogAnimation, Warning, "FUAFRigVMComponent::StaticCallEvent: Could not call event - RigVM is not valid.");
		return;
	}

	FName EventName = InContextData.Get<FUAFScriptContextData>().GetEventName();
	if (!Entry.VM->ContainsEntry(EventName))
	{
		UE_LOGF(LogAnimation, Warning, "FUAFRigVMComponent::StaticCallEvent: Could not call event - VM does not contain event [%ls]", *EventName.ToString());
		return;
	}

	check(Entry.ExtendedExecuteContext.VMHash == Entry.VM->GetVMHash());

	FAnimNextExecuteContext& AnimNextContext = Entry.ExtendedExecuteContext.GetPublicDataSafe<FAnimNextExecuteContext>();
	if (InContextData.GetScriptStruct()->IsChildOf(FUAFAssetContextData::StaticStruct()))
	{
		const FUAFAssetContextData& AssetContextData = InContextData.Get<FUAFAssetContextData>();
		AnimNextContext.SetDeltaTime(AssetContextData.GetDeltaTime());
		if (FAnimNextModuleInstance* ModuleInstance = AssetContextData.GetInstance().GetRootInstance())
		{
			AnimNextContext.SetOwningObject(ModuleInstance->GetObject());
			if (const FUAFMeshTransformComponent* MeshTransformComponent = ModuleInstance->TryGetComponent<FUAFMeshTransformComponent>())
			{
				AnimNextContext.SetToWorldSpaceTransform(MeshTransformComponent->GetMeshTransform());
			}
#if UE_ENABLE_DEBUG_DRAWING
			AnimNextContext.SetDrawInterface(ModuleInstance->GetDebugDrawInterface());
#endif
		}
	}

	// Insert our context data for the scope of execution
	UE::UAF::FScopedExecuteContextData ContextDataScope(AnimNextContext, InContextData);

	// Run the VM for this event
	Entry.VM->ExecuteVM(Entry.ExtendedExecuteContext, EventName);
}

TConstArrayView<UE::UAF::FScriptEventInfo> FUAFRigVMComponent::GetScriptEvents()
{
	if (ImplementedEvents.Num() > 0)
	{
		return ImplementedEvents;
	}

	FUAFAssetInstance& AssetInstance = GetAssetInstance();
	const UUAFRigVMAsset* Asset = AssetInstance.GetAsset<UUAFRigVMAsset>();
	InstanceAssetEntry.VM = Asset->RigVM;
	if (InstanceAssetEntry.VM == nullptr)
	{
		return TConstArrayView<UE::UAF::FScriptEventInfo>();
	}

	// Get all the module events from the VM entry points, sorted by ordering in the frame
	ImplementedEvents.Reset();

	const FRigVMByteCode& ByteCode = InstanceAssetEntry.VM->GetByteCode();
	const TArray<const FRigVMFunction*>& Functions = InstanceAssetEntry.VM->GetFunctions();
	FRigVMInstructionArray Instructions = ByteCode.GetInstructions();
	for (int32 EntryIndex = 0; EntryIndex < ByteCode.NumEntries(); EntryIndex++)
	{
		const FRigVMByteCodeEntry& Entry = ByteCode.GetEntry(EntryIndex);
		const FRigVMInstruction& Instruction = Instructions[Entry.InstructionIndex];
		const FRigVMExecuteOp& Op = ByteCode.GetOpAt<FRigVMExecuteOp>(Instruction);
		const FRigVMFunction* Function = Functions[Op.CallableIndex];
		check(Function != nullptr);

		if (Function->Struct->IsChildOf(FRigUnit_AnimNextModuleEventBase::StaticStruct()))
		{
			TInstancedStruct<FRigUnit_AnimNextModuleEventBase> StructInstance;
			StructInstance.InitializeAsScriptStruct(Function->Struct);
			const FRigUnit_AnimNextModuleEventBase& Event = StructInstance.Get();
			UE::UAF::FScriptEventInfo& NewEvent = ImplementedEvents.AddDefaulted_GetRef();
			NewEvent.Struct = Function->Struct;
			NewEvent.Binding = Event.GetBindingFunction();
			NewEvent.Phase = Event.GetEventPhase();
			NewEvent.TickGroup = Event.GetTickGroup();
			NewEvent.EndTickGroup = Event.GetEndTickGroup();
			NewEvent.SortOrder = Event.GetSortOrder();
			NewEvent.bUserEvent = Event.IsUserEvent();
			NewEvent.bIsTask = Event.IsTask();
			NewEvent.bIsGameThreadTask = Event.IsGameThreadTask();

			FName EventName = Event.GetEventName();

			// User events can override their event name etc. via parameters
			if (Function->Struct->IsChildOf(FRigUnit_AnimNextUserEvent::StaticStruct()))
			{
				// Pull the values out of the literal memory
				FRigVMOperandArray Operands = ByteCode.GetOperandsForCallableOp(Instruction);
				check(Function->ArgumentNames.Num() == Operands.Num());
				int32 NumOperands = Operands.Num();
				for (int32 OperandIndex = 0; OperandIndex < NumOperands; ++OperandIndex)
				{
					const FRigVMOperand& Operand = Operands[OperandIndex];
					FName OperandName = Function->ArgumentNames[OperandIndex];
					if (OperandName == GET_MEMBER_NAME_CHECKED(FRigUnit_AnimNextUserEvent, Name))
					{
						check(Operand.GetMemoryType() == ERigVMMemoryType::Literal);
						EventName = *InstanceAssetEntry.VM->LiteralMemoryStorage.GetData<FName>(Operand.GetRegisterIndex());
					}
					else if (OperandName == GET_MEMBER_NAME_CHECKED(FRigUnit_AnimNextUserEvent, SortOrder))
					{
						check(Operand.GetMemoryType() == ERigVMMemoryType::Literal);
						NewEvent.SortOrder = *InstanceAssetEntry.VM->LiteralMemoryStorage.GetData<int32>(Operand.GetRegisterIndex());
					}
					else if (OperandName == GET_MEMBER_NAME_CHECKED(FRigUnit_AnimNextUserEvent, EndTickGroup))
					{
						check(Operand.GetMemoryType() == ERigVMMemoryType::Literal);
						NewEvent.EndTickGroup = *InstanceAssetEntry.VM->LiteralMemoryStorage.GetData<
							TEnumAsByte<enum ETickingGroup>>(Operand.GetRegisterIndex());
					}
				}
			}

			NewEvent.Event = UE::UAF::FScriptEvent(&FUAFRigVMComponent::StaticCallEvent, EventName);
		}
	}

	Algo::Sort(ImplementedEvents, [](const UE::UAF::FScriptEventInfo& InA, const UE::UAF::FScriptEventInfo& InB)
	{
		if (InA.Phase != InB.Phase)
		{
			return InA.Phase < InB.Phase;
		}
		else if (InA.TickGroup != InB.TickGroup)
		{
			return InA.TickGroup < InB.TickGroup;
		}
		else if (InA.SortOrder != InB.SortOrder)
		{
			return InA.SortOrder < InB.SortOrder;
		}

		// Tie-break sorting on event name for determinism
		return InA.Event.GetEventName().Compare(InB.Event.GetEventName()) < 0;
	});

	return ImplementedEvents;
}
