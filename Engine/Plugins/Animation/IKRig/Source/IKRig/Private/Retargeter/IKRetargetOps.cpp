// Copyright Epic Games, Inc. All Rights Reserved.

#include "Retargeter/IKRetargetOps.h"

#include "IKRig.h"
#include "IKRigLogger.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Retargeter/IKRetargeter.h"
#include "Retargeter/IKRetargetOverrides.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(IKRetargetOps)

#define LOCTEXT_NAMESPACE "RetargetOpBase"

const UClass* FIKRetargetOpSettingsBase::GetControllerType() const
{
	return UIKRetargetOpControllerBase::StaticClass();
}

void UIKRetargetOpControllerBase::ModifyOwningRetargeter() const
{
	if (UIKRetargeter* Retargeter = OwningRetargeter.Get())
	{
		Retargeter->Modify();
		Retargeter->IncrementVersion();
	}
}

FIKRetargetOpSettingsBase::~FIKRetargetOpSettingsBase()
{
	// during the exit purge objects are destroyed in any order, so the controller may already be gone (the strong pointer skips its release then too)
	if (GExitPurge)
	{
		return;
	}

	// the controller is never copied with the settings, so it points here; checked anyway
	if (UIKRetargetOpControllerBase* OpController = Controller.Get())
	{
		if (OpController->OpSettingsToControl == this)
		{
			OpController->bOpSettingsDestroyed = true;
		}
	}
}

bool UIKRetargetOpControllerBase::HasOpSettings(const TCHAR* InFunctionName) const
{
	if (OpSettingsToControl && !bOpSettingsDestroyed)
	{
		return true;
	}
	UE_LOGF(LogIKRig, Warning, "%ls: The op this controller edited is gone (an undo or redo restored the retargeter, the op was removed, or the asset was reloaded).", InFunctionName);
	UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s: The op this controller edited is gone (an undo or redo restored the retargeter, the op was removed, or the asset was reloaded). Get the controller again with GetOpController()."), InFunctionName));
	return false;
}

void UIKRetargetOpControllerBase::ApplySettings(const TCHAR* InFunctionName, const UScriptStruct* InSettingsType, const FIKRetargetOpSettingsBase& InSettings) const
{
	ModifyOwningRetargeter();
#if WITH_EDITORONLY_DATA
	// the op's own name is not a setting: a struct built from scratch would set it to None and the op's details panel would lose the op
	const FName OwningOpName = OpSettingsToControl->OwningOpName;
#endif
	OpSettingsToControl->CopySettingsAtRuntime(&InSettings);
#if WITH_EDITORONLY_DATA
	OpSettingsToControl->OwningOpName = OwningOpName;
#endif

	// a controller on a retarget profile's settings has no owning retargeter and can be called every frame at runtime, so it copies as it
	// always has and reports nothing
	if (!OwningRetargeter.IsValid())
	{
		return;
	}

	// name every requested value the op does not have now
	static const FName ChainNameProperty = TEXT("TargetChainName");
	TArray<FString> NotApplied;
	for (TFieldIterator<FProperty> PropertyIt(InSettingsType); PropertyIt; ++PropertyIt)
	{
		const FProperty* Property = *PropertyIt;
		const void* Requested = Property->ContainerPtrToValuePtr<void>(&InSettings);
		const void* Current = Property->ContainerPtrToValuePtr<void>(OpSettingsToControl);
#if WITH_EDITORONLY_DATA
		if (Property->GetFName() == GET_MEMBER_NAME_CHECKED(FIKRetargetOpSettingsBase, OwningOpName))
		{
			continue;
		}
#endif
		if (Property->Identical(Requested, Current))
		{
			continue;
		}

		// chain settings are copied by chain name, so name the requested chains the op does not have (or did not take as given)
		const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property);
		const FStructProperty* EntryProperty = ArrayProperty ? CastField<FStructProperty>(ArrayProperty->Inner) : nullptr;
		const FNameProperty* EntryNameProperty = EntryProperty ? CastField<FNameProperty>(EntryProperty->Struct->FindPropertyByName(ChainNameProperty)) : nullptr;
		if (EntryNameProperty)
		{
			FScriptArrayHelper RequestedEntries(ArrayProperty, Requested);
			FScriptArrayHelper CurrentEntries(ArrayProperty, Current);
			for (int32 RequestedIndex = 0; RequestedIndex < RequestedEntries.Num(); ++RequestedIndex)
			{
				const uint8* RequestedEntry = RequestedEntries.GetRawPtr(RequestedIndex);
				const FName ChainName = EntryNameProperty->GetPropertyValue_InContainer(RequestedEntry);
				bool bHasChain = false;
				bool bTookEntry = false;
				for (int32 CurrentIndex = 0; CurrentIndex < CurrentEntries.Num() && !bTookEntry; ++CurrentIndex)
				{
					const uint8* CurrentEntry = CurrentEntries.GetRawPtr(CurrentIndex);
					bHasChain |= EntryNameProperty->GetPropertyValue_InContainer(CurrentEntry) == ChainName;
					bTookEntry = EntryProperty->Identical(RequestedEntry, CurrentEntry, PPF_None);
				}
				if (!bTookEntry)
				{
					NotApplied.Add(bHasChain
						? FString::Printf(TEXT("%s entry for chain %s"), *Property->GetName(), *ChainName.ToString())
						: FString::Printf(TEXT("%s entry for chain %s (the op has no chain by that name)"), *Property->GetName(), *ChainName.ToString()));
				}
			}

			// and a chain the request has more than once: the op has one entry per chain, so it keeps one of them
			TArray<FName> SeenChains;
			TArray<FName> RepeatedChains;
			for (int32 RequestedIndex = 0; RequestedIndex < RequestedEntries.Num(); ++RequestedIndex)
			{
				const FName ChainName = EntryNameProperty->GetPropertyValue_InContainer(RequestedEntries.GetRawPtr(RequestedIndex));
				if (SeenChains.Contains(ChainName))
				{
					RepeatedChains.AddUnique(ChainName);
				}
				SeenChains.Add(ChainName);
			}
			for (const FName ChainName : RepeatedChains)
			{
				NotApplied.Add(FString::Printf(TEXT("%s: chain %s is in the request more than once (the op has one entry per chain and keeps one)"), *Property->GetName(), *ChainName.ToString()));
			}

			// and the chains the request left out, which the op keeps: its chains come from its IK Rig, so SetSettings cannot remove one
			for (int32 CurrentIndex = 0; CurrentIndex < CurrentEntries.Num(); ++CurrentIndex)
			{
				const FName ChainName = EntryNameProperty->GetPropertyValue_InContainer(CurrentEntries.GetRawPtr(CurrentIndex));
				bool bRequested = false;
				for (int32 RequestedIndex = 0; RequestedIndex < RequestedEntries.Num() && !bRequested; ++RequestedIndex)
				{
					bRequested = EntryNameProperty->GetPropertyValue_InContainer(RequestedEntries.GetRawPtr(RequestedIndex)) == ChainName;
				}
				if (!bRequested)
				{
					NotApplied.Add(FString::Printf(TEXT("%s: chain %s was left out (the op keeps it; its chains come from its IK Rig)"), *Property->GetName(), *ChainName.ToString()));
				}
			}

			// and the order of the chains both have, which the op keeps: its chains come from its IK Rig, so SetSettings cannot reorder them
			TArray<FName> RequestedOrder;
			TArray<FName> CurrentOrder;
			for (int32 CurrentIndex = 0; CurrentIndex < CurrentEntries.Num(); ++CurrentIndex)
			{
				CurrentOrder.Add(EntryNameProperty->GetPropertyValue_InContainer(CurrentEntries.GetRawPtr(CurrentIndex)));
			}
			for (int32 RequestedIndex = 0; RequestedIndex < RequestedEntries.Num(); ++RequestedIndex)
			{
				const FName ChainName = EntryNameProperty->GetPropertyValue_InContainer(RequestedEntries.GetRawPtr(RequestedIndex));
				if (CurrentOrder.Contains(ChainName) && !RequestedOrder.Contains(ChainName))
				{
					RequestedOrder.Add(ChainName);
				}
			}
			CurrentOrder.RemoveAll([&RequestedOrder](const FName ChainName) { return !RequestedOrder.Contains(ChainName); });
			if (RequestedOrder != CurrentOrder)
			{
				NotApplied.Add(FString::Printf(TEXT("%s: the chain order (the op keeps its chains in the order its IK Rig gives them)"), *Property->GetName()));
			}
			continue;
		}

		NotApplied.Add(FString::Printf(TEXT("%s (SetSettings cannot change it; use this controller's own functions for it)"), *Property->GetName()));
	}

	if (!NotApplied.IsEmpty())
	{
		const FString NotAppliedList = FString::Join(NotApplied, TEXT("; "));
		UE_LOGF(LogIKRig, Warning, "%ls: These settings were not applied: %ls. The others were.", InFunctionName, *NotAppliedList);
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s: These settings were not applied: %s. The others were."), InFunctionName, *NotAppliedList));
	}
}

FIKRetargetOpBase* UIKRetargetOpControllerBase::FindOwnedOp(const FIKRetargetOpBase*& OutParentOp) const
{
	OutParentOp = nullptr;
	UIKRetargeter* Retargeter = OwningRetargeter.Get();
	if (!Retargeter || !OpSettingsToControl)
	{
		return nullptr;
	}

	for (const FInstancedStruct& OpStruct : Retargeter->GetRetargetOps())
	{
		const FIKRetargetOpBase* Op = OpStruct.GetPtr<FIKRetargetOpBase>();
		if (Op && Op->GetSettingsConst() == OpSettingsToControl)
		{
			OutParentOp = Retargeter->GetRetargetOpByName(Op->GetParentOpName());
			return Retargeter->GetRetargetOpByNameNonConst(Op->GetName());
		}
	}
	return nullptr;
}

bool UIKRetargetOpControllerBase::AssignTargetIKRigToOp(const TCHAR* InFunctionName, const UIKRigDefinition* InIKRig) const
{
	const FIKRetargetOpBase* ParentOp = nullptr;
	FIKRetargetOpBase* Op = FindOwnedOp(ParentOp);
	if (!Op)
	{
		UE_LOGF(LogIKRig, Warning, "%ls: This controller edits no op in a retargeter, so there is no op to assign the IK Rig to.", InFunctionName);
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s: This controller edits no op in a retargeter, so there is no op to assign the IK Rig to. Use a controller from the retargeter controller's GetOpController()."), InFunctionName));
		return false;
	}

	ModifyOwningRetargeter();
	Op->OnAssignIKRig(ERetargetSourceOrTarget::Target, InIKRig, ParentOp);

	// child ops take their chains from this op, so they update after it, as they do in the editor's Assign IK Rig
	if (UIKRetargeter* Retargeter = OwningRetargeter.Get())
	{
		TArray<FName> ChildOpNames;
		for (const FInstancedStruct& OpStruct : Retargeter->GetRetargetOps())
		{
			const FIKRetargetOpBase* ChildOp = OpStruct.GetPtr<FIKRetargetOpBase>();
			if (ChildOp && ChildOp->GetParentOpName() == Op->GetName())
			{
				ChildOpNames.Add(ChildOp->GetName());
			}
		}
		for (const FName ChildOpName : ChildOpNames)
		{
			if (FIKRetargetOpBase* ChildOp = Retargeter->GetRetargetOpByNameNonConst(ChildOpName))
			{
				ChildOp->OnAssignIKRig(ERetargetSourceOrTarget::Target, InIKRig, Op);
			}
		}
	}
	return true;
}

UIKRetargetOpControllerBase* FIKRetargetOpSettingsBase::GetController(UObject* Outer)
{
	return CreateControllerIfNeeded(Outer);
}

UIKRetargetOpControllerBase* FIKRetargetOpSettingsBase::CreateControllerIfNeeded(UObject* Outer)
{
	if (!Controller.IsValid())
	{
		const UClass* ClassType = GetControllerType();
		if (ensure(ClassType && ClassType->IsChildOf(UIKRetargetOpControllerBase::StaticClass())))
		{
			Controller = TStrongObjectPtr(NewObject<UIKRetargetOpControllerBase>(Outer, ClassType));
			Controller->OpSettingsToControl = this;
		}
	}
	return Controller.Get();
}

void FIKRetargetOpBase::PostLoad(const FIKRigObjectVersion::Type InVersion)
{
	GetSettings()->PostLoad(InVersion);
}

void FIKRetargetOpBase::SetSettings(const FIKRetargetOpSettingsBase* InSettings)
{
	GetSettings()->CopySettingsAtRuntime(InSettings);
}

#if WITH_EDITOR

void FIKRetargetOpSettingsBase::AssignSkeletonAssets(const USkeleton* InSourceSkeleton, const USkeleton* InTargetSkeleton)
{
	SourceSkeletonAsset = InSourceSkeleton;
	TargetSkeletonAsset = InTargetSkeleton;
}

FName FIKRetargetOpBase::GetDefaultName() const
{
	// calls virtual GetType() to get the derived type
	const UScriptStruct* ScriptStruct = GetType();

	// try to get the "nice name" from metadata
	FString TypeName;
    if (ScriptStruct->HasMetaData(TEXT("DisplayName")))
    {
    	TypeName = ScriptStruct->GetMetaData(TEXT("DisplayName"));
    }

	// if no "DisplayName" metadata is found, fall back to the struct name
	if (TypeName.IsEmpty())
	{
		TypeName = ScriptStruct->GetName();
	}
	
	return FName(TypeName);
}

FText FIKRetargetOpBase::GetWarningMessage() const
{
	if (bIsInitialized)
	{
		if (!IsEnabled())
		{
			return LOCTEXT("OpReadyAndOff", "Ready, but disabled.");
		}

		return LOCTEXT("OpReadyAndOn", "Running.");
	}
	
	return LOCTEXT("OpNotReady", "Not initialized. See output log.");
}

void FOpExecutionTimer::Reset()
{
	TimeThisFrame = 0.0f;
	RunningAverageTime = 0.0f;
}

void FOpExecutionTimer::AddTimeThisFrame(const double InSeconds)
{
	TimeThisFrame += InSeconds;
}

void FOpExecutionTimer::StartNewFrame()
{
	constexpr double FrameWindow = 30.0;
	constexpr double Alpha = 2.0 / (FrameWindow + 1.0);
	RunningAverageTime += Alpha * (TimeThisFrame - RunningAverageTime);

	TimeThisFrame = 0.0f;
}

double FOpExecutionTimer::GetRunningAverage() const
{
	return RunningAverageTime;
}

void FIKRetargetOpBase::GetOverrideableProperties(TSharedPtr<FRetargetPropertyOverrideNode>& OutRootNode) const
{
	const UScriptStruct* SettingsStruct = GetSettingsType();
	const uint8* SettingsData = reinterpret_cast<const uint8*>(GetSettingsConst());
	if (!ensure(SettingsStruct && SettingsData))
	{
		return;
	}

	OutRootNode = MakeShared<FRetargetPropertyOverrideNode>();
	OutRootNode->NodeName = TEXT("Root");
	OutRootNode->AddPropertiesFromStruct(SettingsStruct, SettingsData, TEXT(""));
}

#endif

FName FIKRetargetOpBase::GetName() const
{
	return Name;
}

void FIKRetargetOpBase::SetName(const FName InName)
{
	ensure(InName != NAME_None);
	Name = InName;
#if WITH_EDITOR
	GetSettings()->OwningOpName = GetName();
#endif
}

void FIKRetargetOpBase::SetParentOpName(const FName InName)
{
	ParentOpName = InName;
}

FName FIKRetargetOpBase::GetParentOpName() const
{
	return ParentOpName;
}

void FIKRetargetOpBase::CopySettingsRaw(const FIKRetargetOpSettingsBase* InSettings, const TArray<FName>& InPropertiesToIgnore)
{
	// copy everything except any property that is filtered
	FIKRetargetOpBase::CopyStructProperties(
		GetSettingsType(),
		InSettings,
		GetSettings(),
		InPropertiesToIgnore);
}

void FIKRetargetOpBase::CopyStructProperties(
	const UStruct* InStructType,
	const void* InSrcStruct,
	void* InOutDestStruct,
	const TArray<FName>& InPropertiesToIgnore)
{
	if (!InStructType || !InSrcStruct || !InOutDestStruct)
	{
		return;
	}

	for (TFieldIterator<FProperty> PropIt(InStructType); PropIt; ++PropIt)
	{
		FProperty* Property = *PropIt;
		if (!Property)
		{
			continue;
		}

		// check if this property should be ignored
		if (InPropertiesToIgnore.Contains(Property->GetFName()))
		{
			continue;
		}

		// copy the property value from Src to Dest
		Property->CopyCompleteValue(
			Property->ContainerPtrToValuePtr<void>(InOutDestStruct),
			Property->ContainerPtrToValuePtr<void>(InSrcStruct));
	}
}

#undef LOCTEXT_NAMESPACE
