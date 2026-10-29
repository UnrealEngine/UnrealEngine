// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraEditApiLightweight.h"

#include "AssetOperations/NiagaraSystemAssetOperations.h"
#include "NiagaraCommon.h"
#include "NiagaraEditorModule.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraSystem.h"
#include "ScopedTransaction.h"
#include "Stateless/NiagaraStatelessDistribution.h"
#include "Stateless/NiagaraStatelessEmitter.h"
#include "Stateless/NiagaraStatelessModule.h"
#include "Stateless/NiagaraStatelessSpawnInfo.h"
#include "ViewModels/NiagaraSystemViewModel.h"

#define LOCTEXT_NAMESPACE "NiagaraEditApiLightweight"

namespace UE::Niagara::EditApi::Lightweight::Private
{
	const TCHAR* ModuleClassPrefix = TEXT("NiagaraStatelessModule_");

	FNiagaraEmitterHandle* FindHandle(UNiagaraSystem& System, const FGuid& EmitterHandleId)
	{
		return System.GetEmitterHandles().FindByPredicate([&EmitterHandleId](const FNiagaraEmitterHandle& Handle) { return Handle.GetId() == EmitterHandleId; });
	}

	const FNiagaraEmitterHandle* FindHandle(const UNiagaraSystem& System, const FGuid& EmitterHandleId)
	{
		return System.GetEmitterHandles().FindByPredicate([&EmitterHandleId](const FNiagaraEmitterHandle& Handle) { return Handle.GetId() == EmitterHandleId; });
	}

	UNiagaraStatelessEmitter* FindStatelessEmitter(const UNiagaraSystem* System, const FGuid& EmitterHandleId)
	{
		const FNiagaraEmitterHandle* Handle = System ? FindHandle(*System, EmitterHandleId) : nullptr;
		return Handle && Handle->GetEmitterMode() == ENiagaraEmitterMode::Stateless ? Handle->GetStatelessEmitter() : nullptr;
	}

	FName GetModuleKey(const UNiagaraStatelessModule& Module)
	{
		FString ClassName = Module.GetClass()->GetName();
		ClassName.RemoveFromStart(ModuleClassPrefix);
		return FName(*ClassName);
	}

	/** Objects are passed in rather than a system and handle, so the owning system comes back off the outer chain. */
	void RequestCompileFor(const UObject* Object)
	{
		if (UNiagaraSystem* System = Object ? Object->GetTypedOuter<UNiagaraSystem>() : nullptr)
		{
			System->RequestCompile(false);
		}
	}

	UNiagaraStatelessModule* FindModule(UNiagaraStatelessEmitter& Emitter, FName ModuleName)
	{
		for (const TObjectPtr<UNiagaraStatelessModule>& Module : Emitter.GetModules())
		{
			if (Module && GetModuleKey(*Module) == ModuleName)
			{
				return Module;
			}
		}
		return nullptr;
	}

	/**
	* Resizing SpawnInfos reallocates it, and the spawn rows hold non-owning views into its elements. No property
	* notification reaches the spawn group, so the refresh the System Overview's own add performs has to be driven here.
	*/
	void RefreshOpenSystemEditor(const UObject* Object)
	{
		UNiagaraSystem* System = Object ? Object->GetTypedOuter<UNiagaraSystem>() : nullptr;
		if (System == nullptr)
		{
			return;
		}
		TSharedPtr<FNiagaraSystemViewModel> SystemViewModel = FNiagaraEditorModule::Get().GetExistingViewModelForSystem(System);
		if (SystemViewModel.IsValid())
		{
			SystemViewModel->RefreshAll();
		}
	}

	/**
	* A binding writes only a name and the distribution's own type, so an unknown or mistyped parameter is accepted
	* silently and the value simply never arrives. Resolve it against the system's user parameters instead.
	*/
	bool TryValidateBinding(const UNiagaraSystem& System, const FNiagaraTypeDefinition& ExpectedType, FName Binding, FString& OutError)
	{
		auto WithoutNamespace = [](const FString& In)
		{
			FString Out = In;
			Out.RemoveFromStart(TEXT("User."));
			return Out;
		};
		const FString Wanted = WithoutNamespace(Binding.ToString());
		TArray<FString> Available;
		for (const FNiagaraVariableWithOffset& Parameter : System.GetExposedParameters().ReadParameterVariables())
		{
			const FString Name = WithoutNamespace(Parameter.GetName().ToString());
			Available.Add(Name);
			if (Name.Equals(Wanted, ESearchCase::IgnoreCase))
			{
				if (Parameter.GetType() != ExpectedType)
				{
					OutError = FString::Printf(TEXT("'%s' is a %s parameter, but this distribution binds a %s."), *Binding.ToString(), *Parameter.GetType().GetName(), *ExpectedType.GetName());
					return false;
				}
				return true;
			}
		}
		Available.Sort();
		OutError = FString::Printf(TEXT("The system has no user parameter named '%s'. It has: %s."), *Binding.ToString(), Available.Num() > 0 ? *FString::Join(Available, TEXT(", ")) : TEXT("none"));
		return false;
	}

	/**
	* A valid SourceId must resolve or fail; it never falls back to Index. Falling back silently retargets the edit at
	* whatever entry happens to sit at that index, so a stale id quietly rewrites or deletes the wrong spawn entry.
	*/
	FNiagaraStatelessSpawnInfo* ResolveSpawnInfo(UNiagaraStatelessEmitter& Emitter, const FGuid& SourceId, int32 Index, FString& OutError)
	{
		if (SourceId.IsValid())
		{
			FNiagaraStatelessSpawnInfo* Found = Emitter.FindSpawnInfoBySourceId(SourceId);
			if (!Found)
			{
				OutError = FString::Printf(TEXT("No spawn entry has SourceId %s. It may have been removed; re-read GetSpawnInfos."), *SourceId.ToString());
			}
			return Found;
		}
		FNiagaraStatelessSpawnInfo* ByIndex = Emitter.GetSpawnInfoByIndex(Index);
		if (!ByIndex)
		{
			OutError = FString::Printf(TEXT("No spawn entry at index %d, and no SourceId was given."), Index);
		}
		return ByIndex;
	}

	FNiagaraEditApiSpawnInfo MakeSpawnInfo(const FNiagaraStatelessSpawnInfo& SpawnInfo, int32 Index)
	{
		const FNiagaraStatelessRangeInt AmountRange = SpawnInfo.Amount.CalculateRange();
		const FNiagaraStatelessRangeFloat RateRange = SpawnInfo.Rate.CalculateRange();
		const FNiagaraStatelessRangeFloat ProbabilityRange = SpawnInfo.SpawnProbability.CalculateRange();
		FNiagaraEditApiSpawnInfo Info;
		Info.SourceId = SpawnInfo.SourceId;
		Info.Index = Index;
		Info.Type = SpawnInfo.Type;
		Info.bEnabled = SpawnInfo.bEnabled != 0;
		Info.SpawnTime = SpawnInfo.SpawnTime;
		Info.AmountMin = AmountRange.Min;
		Info.AmountMax = AmountRange.Max;
		Info.RateMin = RateRange.Min;
		Info.RateMax = RateRange.Max;
		Info.bSpawnProbabilityEnabled = SpawnInfo.bSpawnProbabilityEnabled != 0;
		Info.SpawnProbabilityMin = ProbabilityRange.Min;
		Info.SpawnProbabilityMax = ProbabilityRange.Max;
		Info.bLoopCountLimitEnabled = SpawnInfo.bLoopCountLimitEnabled != 0;
		Info.LoopCountLimit = SpawnInfo.LoopCountLimit.CalculateRange().Min;
		return Info;
	}

	void SetRangeInt(FNiagaraDistributionRangeInt& Target, int32 MinValue, int32 MaxValue)
	{
		if (MinValue == MaxValue)
		{
			Target.InitConstant(MinValue);
			return;
		}
		Target.Mode = ENiagaraDistributionMode::UniformRange;
		Target.Min = MinValue;
		Target.Max = MaxValue;
	}

	void SetRangeFloat(FNiagaraDistributionRangeFloat& Target, float MinValue, float MaxValue)
	{
		if (MinValue == MaxValue)
		{
			Target.InitConstant(MinValue);
			return;
		}
		Target.InitRange(MinValue, MaxValue);
	}

	void ApplySpawnInfo(FNiagaraStatelessSpawnInfo& Target, const FNiagaraEditApiSpawnInfo& Source)
	{
		Target.Type = Source.Type;
		Target.bEnabled = Source.bEnabled ? 1 : 0;
		Target.SpawnTime = Source.SpawnTime;
		Target.bSpawnProbabilityEnabled = Source.bSpawnProbabilityEnabled ? 1 : 0;
		Target.bLoopCountLimitEnabled = Source.bLoopCountLimitEnabled ? 1 : 0;
		SetRangeInt(Target.Amount, Source.AmountMin, Source.AmountMax);
		SetRangeFloat(Target.Rate, Source.RateMin, Source.RateMax);
		SetRangeFloat(Target.SpawnProbability, Source.SpawnProbabilityMin, Source.SpawnProbabilityMax);
		SetRangeInt(Target.LoopCountLimit, Source.LoopCountLimit, Source.LoopCountLimit);
	}

	/**
	* The refresh has to come first. A resize reallocates SpawnInfos, the spawn rows hold non-owning views into its
	* elements, and PostEditChangeProperty is what makes the details panel read them.
	* Dispatched through UObject so the call cannot bind directly to the emitter's unexported override.
	*/
	void NotifySpawnInfosChanged(UNiagaraStatelessEmitter& Emitter)
	{
		RefreshOpenSystemEditor(&Emitter);
		FPropertyChangedEvent ChangeEvent(FindFProperty<FProperty>(UNiagaraStatelessEmitter::StaticClass(), TEXT("SpawnInfos")), EPropertyChangeType::ValueSet);
		static_cast<UObject&>(Emitter).PostEditChangeProperty(ChangeEvent);
		RequestCompileFor(&Emitter);
	}

	const UEnum* GetLookupEnum(const FStructProperty& Property)
	{
		return FNiagaraDistributionBase::GetLookupValueModeEnum(&Property);
	}

	TArray<FName> GetAllowedLookupValues(const FStructProperty& Property)
	{
		TArray<FName> Names;
		if (const UEnum* Enum = GetLookupEnum(Property))
		{
			for (int32 Index = 0; Index < Enum->NumEnums() - 1; ++Index)
			{
				Names.Add(FName(*Enum->GetAuthoredNameStringByIndex(Index)));
			}
		}
		return Names;
	}

	bool TryResolveLookupValue(const FStructProperty& Property, FName LookupValue, uint8& OutValue, FString& OutError)
	{
		const UEnum* Enum = GetLookupEnum(Property);
		if (!Enum)
		{
			OutError = FString::Printf(TEXT("'%s' does not expose a lookup value mode."), *Property.GetName());
			return false;
		}
		for (int32 Index = 0; Index < Enum->NumEnums() - 1; ++Index)
		{
			if (Enum->GetAuthoredNameStringByIndex(Index) == LookupValue.ToString())
			{
				OutValue = static_cast<uint8>(Enum->GetValueByIndex(Index));
				return true;
			}
		}
		OutError = FString::Printf(TEXT("'%s' is not a valid lookup value for '%s'. Valid values: %s."), *LookupValue.ToString(), *Property.GetName(), *FString::JoinBy(GetAllowedLookupValues(Property), TEXT(", "), [](const FName& Name) { return Name.ToString(); }));
		return false;
	}

	struct FResolvedDistribution
	{
		UNiagaraStatelessModule* Module = nullptr;
		FStructProperty* Property = nullptr;
		/**
		* The outermost member on the module, which is Property itself unless the path was nested. A change event must
		* name this one: the notification resolves the property against the module object, and a struct-owned property
		* fails the "does not belong to a class" assert in ContainerUObjectPtrToValuePtrInternal.
		*/
		FStructProperty* RootProperty = nullptr;
		/** The struct the property lives in, which is the module itself unless the path was nested. */
		void* Container = nullptr;
		FNiagaraDistributionBase* Distribution = nullptr;
		/** Set instead of Distribution for FNiagaraDistributionRangeInt, which has no common base. */
		FNiagaraDistributionRangeInt* IntDistribution = nullptr;
		int32 NumChannels = 0;

		bool IsInt() const { return IntDistribution != nullptr; }
	};

	bool IsDistributionStruct(const UScriptStruct* Struct)
	{
		return Struct && (Struct->IsChildOf(FNiagaraDistributionBase::StaticStruct()) || Struct == FNiagaraDistributionRangeInt::StaticStruct());
	}

	/** Distributions nest, e.g. DynamicMaterialParameters keeps sixteen behind Parameter0..3, so paths are dotted. */
	void GatherDistributionPaths(const UStruct* Struct, const FString& Prefix, int32 Depth, TArray<FName>& OutPaths)
	{
		if (!Struct || Depth > 3)
		{
			return;
		}
		for (TFieldIterator<FStructProperty> PropertyIt(Struct); PropertyIt; ++PropertyIt)
		{
			if (!PropertyIt->Struct)
			{
				continue;
			}
			const FString Path = Prefix.IsEmpty() ? PropertyIt->GetName() : Prefix + TEXT(".") + PropertyIt->GetName();
			if (IsDistributionStruct(PropertyIt->Struct))
			{
				OutPaths.Add(FName(*Path));
			}
			else
			{
				GatherDistributionPaths(PropertyIt->Struct, Path, Depth + 1, OutPaths);
			}
		}
	}

	bool TryResolveDistribution(UNiagaraStatelessModule* Module, FName PropertyPath, FResolvedDistribution& OutResolved, FString& OutError)
	{
		if (!Module)
		{
			OutError = TEXT("Module is null.");
			return false;
		}
		OutResolved.Module = Module;
		const FString ModuleName = GetModuleKey(*Module).ToString();
		const FName PropertyName = PropertyPath;
		TArray<FString> Segments;
		PropertyPath.ToString().ParseIntoArray(Segments, TEXT("."));
		// Empty and separator-only paths both parse to nothing, which would leave Property unset below.
		if (Segments.IsEmpty())
		{
			TArray<FName> Available;
			GatherDistributionPaths(OutResolved.Module->GetClass(), FString(), 0, Available);
			OutError = FString::Printf(TEXT("Module '%s' has no distribution '%s'. It has: %s."), *ModuleName, *PropertyName.ToString(),
				*FString::JoinBy(Available, TEXT(", "), [](const FName& Name) { return Name.ToString(); }));
			return false;
		}
		const UStruct* Owner = OutResolved.Module->GetClass();
		OutResolved.Container = OutResolved.Module;
		for (int32 Index = 0; Index < Segments.Num(); ++Index)
		{
			FStructProperty* Property = FindFProperty<FStructProperty>(Owner, *Segments[Index]);
			if (!Property || !Property->Struct)
			{
				TArray<FName> Available;
				GatherDistributionPaths(OutResolved.Module->GetClass(), FString(), 0, Available);
				OutError = FString::Printf(TEXT("Module '%s' has no distribution '%s'. It has: %s."), *ModuleName, *PropertyName.ToString(),
					*FString::JoinBy(Available, TEXT(", "), [](const FName& Name) { return Name.ToString(); }));
				return false;
			}
			if (Index == 0)
			{
				OutResolved.RootProperty = Property;
			}
			if (Index == Segments.Num() - 1)
			{
				OutResolved.Property = Property;
				break;
			}
			OutResolved.Container = Property->ContainerPtrToValuePtr<void>(OutResolved.Container);
			Owner = Property->Struct;
		}
		if (!IsDistributionStruct(OutResolved.Property->Struct))
		{
			OutError = FString::Printf(TEXT("'%s' on module '%s' is a %s, not a distribution."), *PropertyName.ToString(), *ModuleName, *OutResolved.Property->Struct->GetName());
			return false;
		}
		if (OutResolved.Property->Struct == FNiagaraDistributionRangeInt::StaticStruct())
		{
			OutResolved.IntDistribution = OutResolved.Property->ContainerPtrToValuePtr<FNiagaraDistributionRangeInt>(OutResolved.Container);
			OutResolved.NumChannels = 1;
			return true;
		}
		OutResolved.Distribution = OutResolved.Property->ContainerPtrToValuePtr<FNiagaraDistributionBase>(OutResolved.Container);
		OutResolved.NumChannels = OutResolved.Distribution->GetBaseNumberOfChannels();
		if (OutResolved.NumChannels <= 0)
		{
			OutError = FString::Printf(TEXT("'%s' reports no channels, so it cannot be written through this API."), *PropertyName.ToString());
			return false;
		}
		return true;
	}

	bool TryExpandChannels(const TArray<float>& In, int32 NumChannels, const TCHAR* ArgumentName, TArray<float>& Out, FString& OutError)
	{
		if (In.Num() == 1)
		{
			Out.Init(In[0], NumChannels);
			return true;
		}
		if (In.Num() == NumChannels)
		{
			Out = In;
			return true;
		}
		OutError = FString::Printf(TEXT("%s expects 1 or %d values, got %d."), ArgumentName, NumChannels, In.Num());
		return false;
	}

	/**
	* An integer distribution is never written through the float setters: a float carries whole numbers exactly only
	* up to 16777216, so a larger value would already have been rounded before it arrived here, with nothing left to
	* detect. The int32 setters are the only way in.
	*/
	bool RejectIntegerDistribution(const FResolvedDistribution& Resolved, const TCHAR* IntFunctionName, FString& OutError)
	{
		if (!Resolved.IsInt())
		{
			return false;
		}
		OutError = FString::Printf(TEXT("'%s' is an integer distribution; use %s, which takes int32."), *Resolved.Property->GetName(), IntFunctionName);
		return true;
	}

	bool AllModesFinite(const TArray<float>& Values, const TCHAR* ArgumentName, FString& OutError)
	{
		for (const float Value : Values)
		{
			if (!FMath::IsFinite(Value))
			{
				OutError = FString::Printf(TEXT("%s must contain finite numbers; NaN and infinity slip past range comparisons."), ArgumentName);
				return false;
			}
		}
		return true;
	}

	bool TryApplyMode(const FResolvedDistribution& Resolved, ENiagaraDistributionMode Mode, FString& OutError)
	{
		if (Resolved.IsInt())
		{
			// FNiagaraDistributionRangeInt has no metadata gate of its own and stores only a constant or a range.
			if (Mode != ENiagaraDistributionMode::UniformConstant && Mode != ENiagaraDistributionMode::UniformRange)
			{
				OutError = FString::Printf(TEXT("'%s' is an integer distribution and takes only a constant or a range."), *Resolved.Property->GetName());
				return false;
			}
			return true;
		}
		if (!Resolved.Distribution->AllowDistributionMode(Mode, Resolved.Property))
		{
			const UEnum* ModeEnum = StaticEnum<ENiagaraDistributionMode>();
			OutError = FString::Printf(TEXT("'%s' does not accept %s mode."), *Resolved.Property->GetName(), ModeEnum ? *ModeEnum->GetAuthoredNameStringByValue(int64(Mode)) : TEXT("that"));
			return false;
		}
		return true;
	}

	/**
	* ChannelConstantsAndRanges is the authored side of a distribution; Values and ValuesTimeRange are regenerated from it.
	* Writing Min/Max or Values directly leaves the baked data stale, which is why every write funnels through here.
	*/
	/** No channel array on an integer distribution, so Min and Max are the authored values rather than a derived copy. */
	void CommitIntValues(const FResolvedDistribution& Resolved, ENiagaraDistributionMode Mode, int32 Min, int32 Max)
	{
		Resolved.Module->Modify();
		if (Mode == ENiagaraDistributionMode::UniformConstant)
		{
			Resolved.IntDistribution->InitConstant(Min);
		}
		else
		{
			Resolved.IntDistribution->Mode = ENiagaraDistributionMode::UniformRange;
			Resolved.IntDistribution->Min = Min;
			Resolved.IntDistribution->Max = Max;
		}
		FPropertyChangedEvent ChangeEvent(Resolved.RootProperty, EPropertyChangeType::ValueSet);
		Resolved.Module->PostEditChangeProperty(ChangeEvent);
	}

	void CommitAuthoredValues(const FResolvedDistribution& Resolved, ENiagaraDistributionMode Mode, TArray<float>&& AuthoredChannels)
	{
		Resolved.Module->Modify();
		Resolved.Distribution->Mode = Mode;
		Resolved.Distribution->ChannelConstantsAndRanges = MoveTemp(AuthoredChannels);
		Resolved.Distribution->ChannelCurves.Reset();
		Resolved.Distribution->UpdateValuesFromDistribution();
		FPropertyChangedEvent ChangeEvent(Resolved.RootProperty, EPropertyChangeType::ValueSet);
		Resolved.Module->PostEditChangeProperty(ChangeEvent);
	}
}

FName UNiagaraEditApiLightweight::CreateLightweightEmitter(UNiagaraSystem* System, FName RequestedName, FString& OutError)
{
	using namespace UE::Niagara::EditApi::Lightweight::Private;
	OutError.Reset();
	if (!System)
	{
		OutError = TEXT("System is null.");
		return NAME_None;
	}
	const FGuid AddedEmitterHandleId = UE::Niagara::AssetOperations::AddStatelessEmitter(*System, RequestedName);
	const FNiagaraEmitterHandle* AddedHandle = FindHandle(*System, AddedEmitterHandleId);
	if (!AddedHandle)
	{
		OutError = TEXT("The emitter handle was not registered on the system.");
		return NAME_None;
	}
	return AddedHandle->GetName();
}

FName UNiagaraEditApiLightweight::CopyEmitterHandle(UNiagaraSystem* SourceSystem, FGuid SourceEmitterHandleId, UNiagaraSystem* TargetSystem, FName RequestedName, FString& OutError)
{
	using namespace UE::Niagara::EditApi::Lightweight::Private;
	OutError.Reset();
	if (!SourceSystem || !TargetSystem)
	{
		OutError = TEXT("Source and target systems must both be valid.");
		return NAME_None;
	}
	if (!FindHandle(*SourceSystem, SourceEmitterHandleId))
	{
		OutError = FString::Printf(TEXT("No emitter handle %s on '%s'."), *SourceEmitterHandleId.ToString(), *SourceSystem->GetPathName());
		return NAME_None;
	}
	const FGuid NewEmitterHandleId = UE::Niagara::AssetOperations::CopyEmitterHandle(*SourceSystem, SourceEmitterHandleId, *TargetSystem, RequestedName);
	const FNiagaraEmitterHandle* NewHandle = FindHandle(*TargetSystem, NewEmitterHandleId);
	if (!NewHandle)
	{
		OutError = TEXT("The duplicated emitter handle was not registered on the target system.");
		return NAME_None;
	}
	return NewHandle->GetName();
}

bool UNiagaraEditApiLightweight::CanDisableModule(const UNiagaraStatelessModule* Module)
{
	return Module != nullptr && Module->CanDisableModule();
}

TArray<FName> UNiagaraEditApiLightweight::GetDistributionPaths(const UNiagaraStatelessModule* Module)
{
	using namespace UE::Niagara::EditApi::Lightweight::Private;
	TArray<FName> Paths;
	if (Module)
	{
		GatherDistributionPaths(Module->GetClass(), FString(), 0, Paths);
	}
	return Paths;
}

FString UNiagaraEditApiLightweight::SetModuleEnabled(UNiagaraStatelessModule* Module, bool bEnabled)
{
	using namespace UE::Niagara::EditApi::Lightweight::Private;
	if (!Module)
	{
		return TEXT("Module is null.");
	}
	if (Module->IsModuleEnabled() == bEnabled)
	{
		return FString();
	}
	if (!Module->CanDisableModule())
	{
		return FString::Printf(TEXT("Module '%s' is mandatory for this template and cannot be toggled."), *GetModuleKey(*Module).ToString());
	}
	const FScopedTransaction Transaction(LOCTEXT("SetModuleEnabled", "Set lightweight module enabled"));
	Module->Modify();
	Module->SetIsModuleEnabled(bEnabled);
	FPropertyChangedEvent ChangeEvent(FindFProperty<FProperty>(UNiagaraStatelessModule::StaticClass(), UNiagaraStatelessModule::PrivateMemberNames::bModuleEnabled), EPropertyChangeType::ValueSet);
	Module->PostEditChangeProperty(ChangeEvent);
	RequestCompileFor(Module);
	return FString();
}

FNiagaraEditApiEmitterLoop UNiagaraEditApiLightweight::GetEmitterLoop(const UNiagaraStatelessEmitter* Emitter)
{
	using namespace UE::Niagara::EditApi::Lightweight::Private;
	FNiagaraEditApiEmitterLoop Loop;
	UNiagaraStatelessEmitter* StatelessEmitter = const_cast<UNiagaraStatelessEmitter*>(Emitter);
	if (!StatelessEmitter)
	{
		return Loop;
	}
	const FNiagaraEmitterStateData& State = StatelessEmitter->GetEmitterState();
	const FNiagaraStatelessRangeFloat Duration = State.LoopDuration.CalculateRange();
	const FNiagaraStatelessRangeFloat Delay = State.LoopDelay.CalculateRange();
	Loop.bIsValid = true;
	Loop.Behavior = State.LoopBehavior;
	Loop.Count = State.LoopCount;
	Loop.DurationMin = Duration.Min;
	Loop.DurationMax = Duration.Max;
	Loop.bDelayEnabled = State.bLoopDelayEnabled != 0;
	Loop.DelayMin = Delay.Min;
	Loop.DelayMax = Delay.Max;
	Loop.bRecalculateDurationEachLoop = State.bRecalculateDurationEachLoop != 0;
	Loop.bRecalculateDelayEachLoop = State.bRecalculateDelayEachLoop != 0;
	Loop.bDelayFirstLoopOnly = State.bDelayFirstLoopOnly != 0;
	return Loop;
}

FString UNiagaraEditApiLightweight::SetEmitterLoop(UNiagaraStatelessEmitter* Emitter, const FNiagaraEditApiEmitterLoop& Loop)
{
	using namespace UE::Niagara::EditApi::Lightweight::Private;
	UNiagaraStatelessEmitter* StatelessEmitter = const_cast<UNiagaraStatelessEmitter*>(Emitter);
	if (!StatelessEmitter)
	{
		return TEXT("Emitter is null.");
	}
	// Finiteness first: a NaN passes every ordering comparison below.
	const TArray<float> LoopNumbers = { Loop.DurationMin, Loop.DurationMax, Loop.DelayMin, Loop.DelayMax };
	FString Error;
	if (!AllModesFinite(LoopNumbers, TEXT("Loop duration and delay"), Error))
	{
		return Error;
	}
	if (Loop.DurationMin > Loop.DurationMax || Loop.DelayMin > Loop.DelayMax)
	{
		return TEXT("Range minimums cannot exceed their maximums.");
	}
	if (Loop.DurationMin < 0.0f || Loop.DelayMin < 0.0f)
	{
		return TEXT("Loop duration and delay cannot be negative.");
	}
	if (Loop.Count < 1)
	{
		return TEXT("Loop count must be at least 1.");
	}
	const FScopedTransaction Transaction(LOCTEXT("SetEmitterLoop", "Set lightweight emitter loop"));
	StatelessEmitter->Modify();
	FNiagaraEmitterStateData State = StatelessEmitter->GetEmitterState();
	State.LoopBehavior = Loop.Behavior;
	State.LoopCount = Loop.Count;
	State.bLoopDelayEnabled = Loop.bDelayEnabled ? 1 : 0;
	State.bRecalculateDurationEachLoop = Loop.bRecalculateDurationEachLoop ? 1 : 0;
	State.bRecalculateDelayEachLoop = Loop.bRecalculateDelayEachLoop ? 1 : 0;
	State.bDelayFirstLoopOnly = Loop.bDelayFirstLoopOnly ? 1 : 0;
	SetRangeFloat(State.LoopDuration, Loop.DurationMin, Loop.DurationMax);
	SetRangeFloat(State.LoopDelay, Loop.DelayMin, Loop.DelayMax);
	StatelessEmitter->SetEmitterState(State);
	RequestCompileFor(StatelessEmitter);
	return FString();
}

TArray<FNiagaraEditApiSpawnInfo> UNiagaraEditApiLightweight::GetSpawnInfos(const UNiagaraStatelessEmitter* Emitter)
{
	using namespace UE::Niagara::EditApi::Lightweight::Private;
	TArray<FNiagaraEditApiSpawnInfo> Infos;
	UNiagaraStatelessEmitter* StatelessEmitter = const_cast<UNiagaraStatelessEmitter*>(Emitter);
	if (!StatelessEmitter)
	{
		return Infos;
	}
	for (int32 Index = 0; Index < StatelessEmitter->GetNumSpawnInfos(); ++Index)
	{
		if (const FNiagaraStatelessSpawnInfo* SpawnInfo = StatelessEmitter->GetSpawnInfoByIndex(Index))
		{
			Infos.Add(MakeSpawnInfo(*SpawnInfo, Index));
		}
	}
	return Infos;
}

FNiagaraEditApiSpawnInfo UNiagaraEditApiLightweight::AddSpawnInfo(UNiagaraStatelessEmitter* Emitter, ENiagaraStatelessSpawnInfoType Type, FString& OutError)
{
	using namespace UE::Niagara::EditApi::Lightweight::Private;
	OutError.Reset();
	UNiagaraStatelessEmitter* StatelessEmitter = const_cast<UNiagaraStatelessEmitter*>(Emitter);
	if (!StatelessEmitter)
	{
		OutError = TEXT("Emitter is null.");
		return FNiagaraEditApiSpawnInfo();
	}
	const FScopedTransaction Transaction(LOCTEXT("AddSpawnInfo", "Add lightweight spawn info"));
	StatelessEmitter->Modify();
	FNiagaraStatelessSpawnInfo& SpawnInfo = StatelessEmitter->AddSpawnInfo();
	SpawnInfo.Type = Type;
	const FGuid NewSourceId = SpawnInfo.SourceId;
	NotifySpawnInfosChanged(*StatelessEmitter);
	const int32 NewIndex = StatelessEmitter->IndexOfSpawnInfoBySourceId(NewSourceId);
	const FNiagaraStatelessSpawnInfo* Added = StatelessEmitter->GetSpawnInfoByIndex(NewIndex);
	return Added ? MakeSpawnInfo(*Added, NewIndex) : FNiagaraEditApiSpawnInfo();
}

FString UNiagaraEditApiLightweight::SetSpawnInfo(UNiagaraStatelessEmitter* Emitter, const FNiagaraEditApiSpawnInfo& SpawnInfo)
{
	using namespace UE::Niagara::EditApi::Lightweight::Private;
	UNiagaraStatelessEmitter* StatelessEmitter = const_cast<UNiagaraStatelessEmitter*>(Emitter);
	if (!StatelessEmitter)
	{
		return TEXT("Emitter is null.");
	}
	FString Error;
	FNiagaraStatelessSpawnInfo* Target = ResolveSpawnInfo(*StatelessEmitter, SpawnInfo.SourceId, SpawnInfo.Index, Error);
	if (!Target)
	{
		return Error;
	}
	// Finiteness first: a NaN passes every ordering comparison below.
	const TArray<float> SpawnNumbers = { SpawnInfo.RateMin, SpawnInfo.RateMax, SpawnInfo.SpawnTime, SpawnInfo.SpawnProbabilityMin, SpawnInfo.SpawnProbabilityMax };
	if (!AllModesFinite(SpawnNumbers, TEXT("Spawn rate, time and probability"), Error))
	{
		return Error;
	}
	if (SpawnInfo.AmountMin > SpawnInfo.AmountMax || SpawnInfo.RateMin > SpawnInfo.RateMax || SpawnInfo.SpawnProbabilityMin > SpawnInfo.SpawnProbabilityMax)
	{
		return TEXT("Range minimums cannot exceed their maximums.");
	}
	if (SpawnInfo.AmountMin < 0 || SpawnInfo.RateMin < 0.0f)
	{
		return TEXT("Spawn count and rate cannot be negative.");
	}
	if (SpawnInfo.SpawnTime < 0.0f)
	{
		return TEXT("Spawn time cannot be negative.");
	}
	if (SpawnInfo.SpawnProbabilityMin < 0.0f || SpawnInfo.SpawnProbabilityMax > 1.0f)
	{
		return TEXT("Spawn probability is a 0 to 1 chance and must stay inside that range.");
	}
	if (SpawnInfo.LoopCountLimit < 1)
	{
		return TEXT("Loop count limit must be at least 1.");
	}
	const FScopedTransaction Transaction(LOCTEXT("SetSpawnInfo", "Set lightweight spawn info"));
	StatelessEmitter->Modify();
	if (!Target->SourceId.IsValid())
	{
		Target->SourceId = FGuid::NewGuid();
	}
	ApplySpawnInfo(*Target, SpawnInfo);
	NotifySpawnInfosChanged(*StatelessEmitter);
	return FString();
}

FString UNiagaraEditApiLightweight::RemoveSpawnInfo(UNiagaraStatelessEmitter* Emitter, FGuid SourceId, int32 Index)
{
	using namespace UE::Niagara::EditApi::Lightweight::Private;
	UNiagaraStatelessEmitter* StatelessEmitter = const_cast<UNiagaraStatelessEmitter*>(Emitter);
	if (!StatelessEmitter)
	{
		return TEXT("Emitter is null.");
	}
	FString Error;
	const FNiagaraStatelessSpawnInfo* Target = ResolveSpawnInfo(*StatelessEmitter, SourceId, Index, Error);
	if (!Target)
	{
		return Error;
	}
	FGuid SourceIdToRemove = Target->SourceId;
	if (!SourceIdToRemove.IsValid())
	{
		return TEXT("That spawn entry has no SourceId, so the engine cannot remove it. Write it once through SetSpawnInfo, which assigns one.");
	}
	const FScopedTransaction Transaction(LOCTEXT("RemoveSpawnInfo", "Remove lightweight spawn info"));
	StatelessEmitter->Modify();
	StatelessEmitter->RemoveSpawnInfoBySourceId(SourceIdToRemove);
	NotifySpawnInfosChanged(*StatelessEmitter);
	return FString();
}

FNiagaraEditApiDistributionInfo UNiagaraEditApiLightweight::GetDistribution(const UNiagaraStatelessModule* Module, FName PropertyPath)
{
	using namespace UE::Niagara::EditApi::Lightweight::Private;
	FNiagaraEditApiDistributionInfo Info;
	FResolvedDistribution Resolved;
	FString Error;
	if (!TryResolveDistribution(const_cast<UNiagaraStatelessModule*>(Module), PropertyPath, Resolved, Error))
	{
		Info.Error = Error;
		return Info;
	}
	Info.bIsValid = true;
	Info.PropertyName = PropertyPath;
	Info.NumChannels = Resolved.NumChannels;
	if (Resolved.IsInt())
	{
		const FNiagaraStatelessRangeInt Range = Resolved.IntDistribution->CalculateRange();
		Info.bIsInteger = true;
		Info.Mode = Resolved.IntDistribution->Mode;
		Info.IntValues = { Range.Min, Range.Max };
		Info.AddressMode = Resolved.IntDistribution->GetAddressMode();
		Info.Binding = Resolved.IntDistribution->ParameterBinding.GetName().ToString();
		Info.BindingTypeName = FNiagaraTypeDefinition::GetIntDef().GetName();
		Info.AllowedModes = { ENiagaraDistributionMode::UniformConstant, ENiagaraDistributionMode::UniformRange };
		Info.SettableModes = Info.AllowedModes;
		return Info;
	}
	Info.Mode = Resolved.Distribution->Mode;
	Info.FloatValues = Resolved.Distribution->ChannelConstantsAndRanges;
	Info.AddressMode = Resolved.Distribution->GetAddressMode();
	Info.InterpolationMode = Resolved.Distribution->GetInterpolationMode();
	Info.Binding = Resolved.Distribution->ParameterBinding.GetName().ToString();
	Info.BindingTypeName = Resolved.Distribution->GetBindingTypeDef().GetName();
	Info.AllowedLookupValues = GetAllowedLookupValues(*Resolved.Property);
	// Only in a curve mode: the keys survive a switch to another mode, and reporting them regardless lets a client
	// consume the leftovers of whatever was authored before.
	if (Resolved.Distribution->IsCurve() || Resolved.Distribution->IsGradient())
	{
		if (Resolved.Distribution->ChannelCurves.Num() > 0)
		{
			// Times come from the first channel; the setters author every channel with the same key times.
			for (const FRichCurveKey& Key : Resolved.Distribution->ChannelCurves[0].Keys)
			{
				Info.CurveTimes.Add(Key.Time);
			}
			for (int32 KeyIndex = 0; KeyIndex < Info.CurveTimes.Num(); ++KeyIndex)
			{
				for (const FRichCurve& Curve : Resolved.Distribution->ChannelCurves)
				{
					Info.CurveValues.Add(Curve.Keys.IsValidIndex(KeyIndex) ? Curve.Keys[KeyIndex].Value : 0.0f);
				}
			}
		}
	}
	if (const UEnum* LookupEnum = GetLookupEnum(*Resolved.Property))
	{
		Info.LookupValue = FName(*LookupEnum->GetAuthoredNameStringByValue(int64(Resolved.Distribution->GetLookupValueMode())));
	}
	const UEnum* ModeEnum = StaticEnum<ENiagaraDistributionMode>();
	for (int32 Index = 0; ModeEnum && Index < ModeEnum->NumEnums() - 1; ++Index)
	{
		const ENiagaraDistributionMode Mode = static_cast<ENiagaraDistributionMode>(ModeEnum->GetValueByIndex(Index));
		if (Resolved.Distribution->AllowDistributionMode(Mode, Resolved.Property))
		{
			Info.AllowedModes.Add(Mode);
			if (Mode != ENiagaraDistributionMode::Expression && Mode != ENiagaraDistributionMode::ColorGradient)
			{
				Info.SettableModes.Add(Mode);
			}
		}
	}
	return Info;
}

FString UNiagaraEditApiLightweight::SetDistributionConstant(UNiagaraStatelessModule* Module, FName PropertyPath, const TArray<float>& Value)
{
	using namespace UE::Niagara::EditApi::Lightweight::Private;
	FString Error;
	FResolvedDistribution Resolved;
	if (!TryResolveDistribution(const_cast<UNiagaraStatelessModule*>(Module), PropertyPath, Resolved, Error))
	{
		return Error;
	}
	if (RejectIntegerDistribution(Resolved, TEXT("SetIntDistributionConstant"), Error))
	{
		return Error;
	}
	const bool bUniform = Value.Num() == 1;
	const ENiagaraDistributionMode Mode = bUniform ? ENiagaraDistributionMode::UniformConstant : ENiagaraDistributionMode::NonUniformConstant;
	TArray<float> Authored;
	if (!AllModesFinite(Value, TEXT("Value"), Error)
		|| !TryExpandChannels(Value, Resolved.NumChannels, TEXT("Value"), Authored, Error) || !TryApplyMode(Resolved, Mode, Error))
	{
		return Error;
	}
	if (bUniform)
	{
		Authored.SetNum(1);
	}
	const FScopedTransaction Transaction(LOCTEXT("SetDistributionConstant", "Set lightweight distribution constant"));
	CommitAuthoredValues(Resolved, Mode, MoveTemp(Authored));
	RequestCompileFor(Module);
	return FString();
}

FString UNiagaraEditApiLightweight::SetDistributionRange(UNiagaraStatelessModule* Module, FName PropertyPath, const TArray<float>& Min, const TArray<float>& Max)
{
	using namespace UE::Niagara::EditApi::Lightweight::Private;
	FString Error;
	FResolvedDistribution Resolved;
	if (!TryResolveDistribution(const_cast<UNiagaraStatelessModule*>(Module), PropertyPath, Resolved, Error))
	{
		return Error;
	}
	if (RejectIntegerDistribution(Resolved, TEXT("SetIntDistributionRange"), Error))
	{
		return Error;
	}
	const bool bUniform = Min.Num() == 1 && Max.Num() == 1;
	const ENiagaraDistributionMode Mode = bUniform ? ENiagaraDistributionMode::UniformRange : ENiagaraDistributionMode::NonUniformRange;
	TArray<float> ExpandedMin;
	TArray<float> ExpandedMax;
	if (!AllModesFinite(Min, TEXT("Min"), Error) || !AllModesFinite(Max, TEXT("Max"), Error)
		|| !TryExpandChannels(Min, Resolved.NumChannels, TEXT("Min"), ExpandedMin, Error) || !TryExpandChannels(Max, Resolved.NumChannels, TEXT("Max"), ExpandedMax, Error)
		|| !TryApplyMode(Resolved, Mode, Error))
	{
		return Error;
	}
	// Matching the spawn and loop setters, which reject this: a reversed range reads back inverted and is never meant.
	for (int32 Channel = 0; Channel < ExpandedMin.Num(); ++Channel)
	{
		if (ExpandedMin[Channel] > ExpandedMax[Channel])
		{
			return FString::Printf(TEXT("Min cannot exceed Max; channel %d is %g to %g."), Channel, ExpandedMin[Channel], ExpandedMax[Channel]);
		}
	}
	TArray<float> Authored;
	if (bUniform)
	{
		Authored = { Min[0], Max[0] };
	}
	else
	{
		Authored = MoveTemp(ExpandedMin);
		Authored.Append(ExpandedMax);
	}
	const FScopedTransaction Transaction(LOCTEXT("SetDistributionRange", "Set lightweight distribution range"));
	CommitAuthoredValues(Resolved, Mode, MoveTemp(Authored));
	RequestCompileFor(Module);
	return FString();
}

TArray<FName> UNiagaraEditApiLightweight::GetUnresolvedBindings(const UNiagaraStatelessEmitter* Emitter)
{
	using namespace UE::Niagara::EditApi::Lightweight::Private;
	TArray<FName> Unresolved;
	const UNiagaraSystem* OwningSystem = Emitter ? Emitter->GetTypedOuter<UNiagaraSystem>() : nullptr;
	if (!OwningSystem)
	{
		return Unresolved;
	}
	for (UNiagaraStatelessModule* Module : const_cast<UNiagaraStatelessEmitter*>(Emitter)->GetModules())
	{
		for (const FName PropertyPath : UNiagaraEditApiLightweight::GetDistributionPaths(Module))
		{
			FString Error;
			FResolvedDistribution Resolved;
			if (!TryResolveDistribution(Module, PropertyPath, Resolved, Error) || Resolved.IsInt())
			{
				continue;
			}
			if (Resolved.Distribution->Mode != ENiagaraDistributionMode::Binding)
			{
				continue;
			}
			const FName Binding = Resolved.Distribution->ParameterBinding.GetName();
			if (!TryValidateBinding(*OwningSystem, Resolved.Distribution->GetBindingTypeDef(), Binding, Error))
			{
				Unresolved.AddUnique(Binding);
			}
		}
	}
	return Unresolved;
}

FString UNiagaraEditApiLightweight::SetIntDistributionConstant(UNiagaraStatelessModule* Module, FName PropertyPath, int32 Value)
{
	return UNiagaraEditApiLightweight::SetIntDistributionRange(Module, PropertyPath, Value, Value);
}

FString UNiagaraEditApiLightweight::SetIntDistributionRange(UNiagaraStatelessModule* Module, FName PropertyPath, int32 Min, int32 Max)
{
	using namespace UE::Niagara::EditApi::Lightweight::Private;
	FString Error;
	FResolvedDistribution Resolved;
	if (!TryResolveDistribution(const_cast<UNiagaraStatelessModule*>(Module), PropertyPath, Resolved, Error))
	{
		return Error;
	}
	if (!Resolved.IsInt())
	{
		return FString::Printf(TEXT("'%s' is not an integer distribution; use SetDistributionConstant or SetDistributionRange."), *PropertyPath.ToString());
	}
	if (Min > Max)
	{
		return FString::Printf(TEXT("Min cannot exceed Max; got %d to %d."), Min, Max);
	}
	const ENiagaraDistributionMode Mode = Min == Max ? ENiagaraDistributionMode::UniformConstant : ENiagaraDistributionMode::UniformRange;
	if (!TryApplyMode(Resolved, Mode, Error))
	{
		return Error;
	}
	const FScopedTransaction Transaction(LOCTEXT("SetIntDistribution", "Set lightweight integer distribution"));
	CommitIntValues(Resolved, Mode, Min, Max);
	RequestCompileFor(Module);
	return FString();
}

FString UNiagaraEditApiLightweight::SetDistributionArray(UNiagaraStatelessModule* Module, FName PropertyPath, const TArray<float>& Values, FName LookupValue, ENiagaraDistributionAddressMode AddressMode, ENiagaraDistributionInterpolationMode InterpolationMode)
{
	using namespace UE::Niagara::EditApi::Lightweight::Private;
	FString Error;
	FResolvedDistribution Resolved;
	if (!TryResolveDistribution(const_cast<UNiagaraStatelessModule*>(Module), PropertyPath, Resolved, Error))
	{
		return Error;
	}
	if (!TryApplyMode(Resolved, ENiagaraDistributionMode::Array, Error) || !AllModesFinite(Values, TEXT("Values"), Error))
	{
		return Error;
	}
	if (Values.Num() == 0 || (Values.Num() % Resolved.NumChannels) != 0)
	{
		return FString::Printf(TEXT("Values must be a non-empty multiple of %d (one entry per %d channels), got %d."), Resolved.NumChannels, Resolved.NumChannels, Values.Num());
	}
	uint8 ResolvedLookup = Resolved.Distribution->GetLookupValueMode();
	if (!LookupValue.IsNone() && !TryResolveLookupValue(*Resolved.Property, LookupValue, ResolvedLookup, Error))
	{
		return Error;
	}
	const FScopedTransaction Transaction(LOCTEXT("SetDistributionArray", "Set lightweight distribution array"));
	Resolved.Module->Modify();
	Resolved.Distribution->SetAddressMode(AddressMode);
	Resolved.Distribution->SetInterpolationMode(InterpolationMode);
	Resolved.Distribution->SetLookupValueMode(ResolvedLookup);
	CommitAuthoredValues(Resolved, ENiagaraDistributionMode::Array, TArray<float>(Values));
	RequestCompileFor(Module);
	return FString();
}

FString UNiagaraEditApiLightweight::SetDistributionCurve(UNiagaraStatelessModule* Module, FName PropertyPath, const TArray<float>& Times, const TArray<float>& Values, FName LookupValue)
{
	using namespace UE::Niagara::EditApi::Lightweight::Private;
	FString Error;
	FResolvedDistribution Resolved;
	if (!TryResolveDistribution(const_cast<UNiagaraStatelessModule*>(Module), PropertyPath, Resolved, Error))
	{
		return Error;
	}
	if (Times.Num() < 2)
	{
		return TEXT("A curve needs at least two keys.");
	}
	if (!AllModesFinite(Times, TEXT("Times"), Error) || !AllModesFinite(Values, TEXT("Values"), Error))
	{
		return Error;
	}
	const bool bUniform = Values.Num() == Times.Num();
	if (!bUniform && Values.Num() != Times.Num() * Resolved.NumChannels)
	{
		return FString::Printf(TEXT("Values must hold either %d entries, one per time, or %d, which is %d channels per time. Got %d."),
			Times.Num(), Times.Num() * Resolved.NumChannels, Resolved.NumChannels, Values.Num());
	}
	for (int32 Index = 1; Index < Times.Num(); ++Index)
	{
		if (Times[Index] <= Times[Index - 1])
		{
			return TEXT("Curve times must increase.");
		}
	}
	const ENiagaraDistributionMode Mode = bUniform ? ENiagaraDistributionMode::UniformCurve : ENiagaraDistributionMode::NonUniformCurve;
	if (!TryApplyMode(Resolved, Mode, Error))
	{
		return Error;
	}
	uint8 ResolvedLookup = Resolved.Distribution->GetLookupValueMode();
	if (!LookupValue.IsNone() && !TryResolveLookupValue(*Resolved.Property, LookupValue, ResolvedLookup, Error))
	{
		return Error;
	}
	const int32 NumCurves = bUniform ? 1 : Resolved.NumChannels;
	TArray<FRichCurve> Curves;
	Curves.SetNum(NumCurves);
	for (int32 Curve = 0; Curve < NumCurves; ++Curve)
	{
		for (int32 Key = 0; Key < Times.Num(); ++Key)
		{
			const float Value = bUniform ? Values[Key] : Values[(Key * Resolved.NumChannels) + Curve];
			// Linear so the baked LUT passes through the authored values; an auto tangent would overshoot them.
			Curves[Curve].SetKeyInterpMode(Curves[Curve].AddKey(Times[Key], Value), RCIM_Linear);
		}
	}
	const FScopedTransaction Transaction(LOCTEXT("SetDistributionCurve", "Set lightweight distribution curve"));
	Resolved.Module->Modify();
	Resolved.Distribution->SetLookupValueMode(ResolvedLookup);
	Resolved.Distribution->Mode = Mode;
	Resolved.Distribution->ChannelConstantsAndRanges.Reset();
	Resolved.Distribution->ChannelCurves = MoveTemp(Curves);
	Resolved.Distribution->UpdateValuesFromDistribution();
	FPropertyChangedEvent ChangeEvent(Resolved.RootProperty, EPropertyChangeType::ValueSet);
	Resolved.Module->PostEditChangeProperty(ChangeEvent);
	RequestCompileFor(Module);
	return FString();
}

FString UNiagaraEditApiLightweight::CanBindDistribution(const UNiagaraStatelessModule* Module, FName PropertyPath, FName Binding)
{
	using namespace UE::Niagara::EditApi::Lightweight::Private;
	FString Error;
	FResolvedDistribution Resolved;
	if (!TryResolveDistribution(const_cast<UNiagaraStatelessModule*>(Module), PropertyPath, Resolved, Error))
	{
		return Error;
	}
	if (!TryApplyMode(Resolved, ENiagaraDistributionMode::Binding, Error))
	{
		return Error;
	}
	const FNiagaraTypeDefinition BindingType = Resolved.Distribution->GetBindingTypeDef();
	if (!BindingType.IsValid())
	{
		return FString::Printf(TEXT("'%s' has no bindable type."), *PropertyPath.ToString());
	}
	const UNiagaraSystem* OwningSystem = Module->GetTypedOuter<UNiagaraSystem>();
	if (!OwningSystem)
	{
		return TEXT("The module does not belong to a system, so a binding cannot be resolved.");
	}
	TryValidateBinding(*OwningSystem, BindingType, Binding, Error);
	return Error;
}

FString UNiagaraEditApiLightweight::SetDistributionBinding(UNiagaraStatelessModule* Module, FName PropertyPath, FName Binding)
{
	using namespace UE::Niagara::EditApi::Lightweight::Private;
	// Asking the same question the check does, so a caller that preflighted cannot get a different answer here.
	FString Error = UNiagaraEditApiLightweight::CanBindDistribution(Module, PropertyPath, Binding);
	if (!Error.IsEmpty())
	{
		return Error;
	}
	FResolvedDistribution Resolved;
	if (!TryResolveDistribution(Module, PropertyPath, Resolved, Error))
	{
		return Error;
	}
	const FNiagaraTypeDefinition BindingType = Resolved.Distribution->GetBindingTypeDef();
	const FScopedTransaction Transaction(LOCTEXT("SetDistributionBinding", "Set lightweight distribution binding"));
	Resolved.Module->Modify();
	Resolved.Distribution->Mode = ENiagaraDistributionMode::Binding;
	Resolved.Distribution->ParameterBinding = FNiagaraVariableBase(BindingType, Binding);
	FPropertyChangedEvent ChangeEvent(Resolved.RootProperty, EPropertyChangeType::ValueSet);
	Resolved.Module->PostEditChangeProperty(ChangeEvent);
	RequestCompileFor(Module);
	return FString();
}

#undef LOCTEXT_NAMESPACE
