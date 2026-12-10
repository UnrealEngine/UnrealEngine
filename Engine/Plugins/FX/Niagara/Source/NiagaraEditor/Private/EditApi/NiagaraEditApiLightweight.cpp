// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraEditApiLightweight.h"

#include "AssetOperations/NiagaraStatelessAssetOperations.h"
#include "AssetOperations/NiagaraSystemAssetOperations.h"
#include "EditApi/NiagaraEditApiUtilities.h"
#include "NiagaraCommon.h"
#include "NiagaraConstants.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeParameterMapBase.h"
#include "NiagaraParameterCollection.h"
#include "NiagaraParameterMapHistory.h"
#include "NiagaraParameterReferences.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraSystem.h"
#include "PropertyBindingDataView.h"
#include "Stateless/NiagaraStatelessDistribution.h"
#include "Stateless/NiagaraStatelessEmitter.h"
#include "Stateless/NiagaraStatelessModule.h"
#include "Stateless/NiagaraStatelessSpawnInfo.h"

#define LOCTEXT_NAMESPACE "NiagaraEditApiLightweight"

namespace NiagaraEditApiLightweightPrivate
{
	using UE::Niagara::EditApi::FormatId;
	using UE::Niagara::EditApi::RaiseError;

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

	/** A module reads as its stack name; anything else, such as an emitter holding state distributions, as its class. */
	FString GetOwnerDisplayName(const UObject& Object)
	{
		if (const UNiagaraStatelessModule* Module = Cast<UNiagaraStatelessModule>(&Object))
		{
			return GetModuleKey(*Module).ToString();
		}
		return Object.GetClass()->GetName();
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

	FString WithoutUserNamespace(const FString& In)
	{
		FString Out = In;
		Out.RemoveFromStart(TEXT("User."));
		return Out;
	}

	/** An unknown or mistyped binding is otherwise accepted silently and never receives a value. OutParameter is the system's own spelling. */
	bool TryValidateBinding(const UNiagaraSystem& System, const FNiagaraTypeDefinition& ExpectedType, FName Binding, FNiagaraVariableBase& OutParameter, FString& OutError)
	{
		const FString Wanted = WithoutUserNamespace(Binding.ToString());
		TArray<FString> Available;
		for (const FNiagaraVariableWithOffset& Parameter : System.GetExposedParameters().ReadParameterVariables())
		{
			const FString Name = WithoutUserNamespace(Parameter.GetName().ToString());
			Available.Add(Name);
			if (Name.Equals(Wanted, ESearchCase::IgnoreCase))
			{
				if (Parameter.GetType() != ExpectedType)
				{
					OutError = FString::Printf(TEXT("'%s' is a %s parameter, but this distribution binds a %s."), *Binding.ToString(), *Parameter.GetType().GetName(), *ExpectedType.GetName());
					return false;
				}
				OutParameter = Parameter;
				return true;
			}
		}
		Available.Sort();
		OutError = FString::Printf(TEXT("The system has no user parameter named '%s'. It has: %s."), *Binding.ToString(), Available.Num() > 0 ? *FString::Join(Available, TEXT(", ")) : TEXT("none"));
		return false;
	}

	/** The non-User parameters the stack's binding picker offers, matched on exact name and type as the runtime does. */
	bool IsSystemOrCollectionParameter(const UNiagaraSystem& System, const FNiagaraVariableBase& Parameter)
	{
		if (Parameter.IsInNameSpace(FNiagaraConstants::SystemNamespaceString))
		{
			const UNiagaraScript* SystemUpdateScript = System.GetSystemUpdateScript();
			const UNiagaraScriptSource* Source = SystemUpdateScript ? Cast<UNiagaraScriptSource>(SystemUpdateScript->GetLatestSource()) : nullptr;
			if (!Source)
			{
				return false;
			}
			for (const FNiagaraParameterMapHistory& History : UNiagaraNodeParameterMapBase::GetParameterMaps(Source->NodeGraph))
			{
				if (History.Variables.ContainsByPredicate([&Parameter](const FNiagaraVariableBase& Variable) { return Variable == Parameter; }))
				{
					return true;
				}
			}
			return false;
		}
		TArray<UNiagaraParameterCollection*> Collections;
		FNiagaraEditorUtilities::GetAvailableParameterCollections(Collections);
		return Collections.ContainsByPredicate([&Parameter](const UNiagaraParameterCollection* Collection) { return Collection && Collection->GetParameters().Contains(Parameter); });
	}

	/** A stale id must fail; addressing by index would silently retarget the edit after a remove. */
	FNiagaraStatelessSpawnInfo* ResolveSpawnInfo(UNiagaraStatelessEmitter& Emitter, const FNiagaraEditApiLightweightSpawnInfoId& SpawnInfoId, FString& OutError)
	{
		if (!SpawnInfoId.SourceId.IsValid())
		{
			OutError = TEXT("The spawn info id is empty. CreateSpawnInfo returns one, and GetSpawnInfos lists them.");
			return nullptr;
		}
		if (SpawnInfoId.Emitter != &Emitter)
		{
			OutError = FString::Printf(TEXT("Spawn entry %s belongs to '%s', not '%s'. Pass the emitter it came from, or read this emitter's ids with GetSpawnInfos."), *FormatId(SpawnInfoId.SourceId), *GetNameSafe(SpawnInfoId.Emitter), *Emitter.GetName());
			return nullptr;
		}
		FNiagaraStatelessSpawnInfo* Found = Emitter.FindSpawnInfoBySourceId(SpawnInfoId.SourceId);
		if (!Found)
		{
			OutError = FString::Printf(TEXT("'%s' has no spawn entry %s. It may have been removed; re-read GetSpawnInfos."), *Emitter.GetName(), *FormatId(SpawnInfoId.SourceId));
		}
		return Found;
	}

	bool IsDistributionOwner(const UObject* Object)
	{
		return Object && (Object->IsA<UNiagaraStatelessModule>() || Object->IsA<UNiagaraStatelessEmitter>());
	}

	FString NotADistributionOwnerError(const UObject* Object)
	{
		return FString::Printf(TEXT("'%s' is not a lightweight module or emitter. GetModules lists an emitter's modules, and a lightweight handle's StatelessEmitter is the emitter."), *GetPathNameSafe(Object));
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
		UObject* Owner = nullptr;
		FStructProperty* Property = nullptr;
		/** Owner's outermost member holding Property, which change events must name; a struct-owned property asserts. */
		FStructProperty* RootProperty = nullptr;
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

	/** Distributions held directly by the owner, and those one struct deep such as Parameter0.XChannelDistribution. */
	TArray<FNiagaraEditApiLightweightDistributionRef> GatherDistributions(UObject& Owner)
	{
		TArray<FNiagaraEditApiLightweightDistributionRef> Distributions;
		for (TFieldIterator<FStructProperty> PropertyIt(Owner.GetClass()); PropertyIt; ++PropertyIt)
		{
			if (!PropertyIt->HasAnyPropertyFlags(CPF_Edit))
			{
				continue;
			}
			FPropertyBindingPath Path;
			Path.AddPathSegment(PropertyIt->GetFName());
			if (IsDistributionStruct(PropertyIt->Struct))
			{
				Distributions.Emplace(&Owner, Path);
				continue;
			}
			for (TFieldIterator<FStructProperty> MemberIt(PropertyIt->Struct); MemberIt; ++MemberIt)
			{
				if (MemberIt->HasAnyPropertyFlags(CPF_Edit) && IsDistributionStruct(MemberIt->Struct))
				{
					FPropertyBindingPath MemberPath = Path;
					MemberPath.AddPathSegment(MemberIt->GetFName());
					Distributions.Emplace(&Owner, MemberPath);
				}
			}
		}
		return Distributions;
	}

	FString NoSuchDistributionError(UObject& Owner, const FNiagaraEditApiLightweightDistributionRef& Distribution)
	{
		return FString::Printf(TEXT("'%s' has no distribution '%s'. It has: %s."), *GetOwnerDisplayName(Owner), *Distribution.ToDisplayString(),
			*FString::JoinBy(GatherDistributions(Owner), TEXT(", "), [](const FNiagaraEditApiLightweightDistributionRef& Available) { return Available.ToDisplayString(); }));
	}

	bool TryResolveDistribution(const FNiagaraEditApiLightweightDistributionRef& Distribution, FResolvedDistribution& OutResolved, FString& OutError)
	{
		UObject* Owner = Distribution.Owner.Get();
		if (!Owner)
		{
			OutError = TEXT("Object is null.");
			return false;
		}
		OutResolved.Owner = Owner;
		// Only the shapes GatherDistributions returns: editable struct members, at most one struct deep, never array elements.
		const FPropertyBindingPath& Path = Distribution.Path;
		TArray<FPropertyBindingPathIndirection, TInlineAllocator<16>> Indirections;
		if (Path.IsPathEmpty() || Path.NumSegments() > 2 || !Path.ResolveIndirectionsWithValue(FPropertyBindingDataView(Owner), Indirections) || Indirections.Num() != Path.NumSegments())
		{
			OutError = NoSuchDistributionError(*Owner, Distribution);
			return false;
		}
		for (const FPropertyBindingPathIndirection& Indirection : Indirections)
		{
			const FStructProperty* StructProperty = CastField<FStructProperty>(Indirection.GetProperty());
			if (!StructProperty || !StructProperty->Struct || Indirection.GetAccessType() != EPropertyBindingPropertyAccessType::Offset || !StructProperty->HasAnyPropertyFlags(CPF_Edit))
			{
				OutError = NoSuchDistributionError(*Owner, Distribution);
				return false;
			}
		}
		const FPropertyBindingPathIndirection& Leaf = Indirections.Last();
		OutResolved.RootProperty = const_cast<FStructProperty*>(CastField<FStructProperty>(Indirections[0].GetProperty()));
		OutResolved.Property = const_cast<FStructProperty*>(CastField<FStructProperty>(Leaf.GetProperty()));
		const FString PropertyName = Distribution.ToDisplayString();
		if (!IsDistributionStruct(OutResolved.Property->Struct))
		{
			OutError = FString::Printf(TEXT("'%s' on '%s' is a %s, not a distribution."), *PropertyName, *GetOwnerDisplayName(*Owner), *OutResolved.Property->Struct->GetName());
			return false;
		}
		if (OutResolved.Property->Struct == FNiagaraDistributionRangeInt::StaticStruct())
		{
			OutResolved.IntDistribution = static_cast<FNiagaraDistributionRangeInt*>(Leaf.GetMutablePropertyAddress());
			OutResolved.NumChannels = 1;
			return true;
		}
		OutResolved.Distribution = static_cast<FNiagaraDistributionBase*>(Leaf.GetMutablePropertyAddress());
		OutResolved.NumChannels = OutResolved.Distribution->GetBaseNumberOfChannels();
		if (OutResolved.NumChannels <= 0)
		{
			OutError = FString::Printf(TEXT("'%s' reports no channels, so it cannot be written through this API."), *PropertyName);
			return false;
		}
		return true;
	}

	/** Raises and returns false when the reference does not resolve. */
	bool ResolveOrRaise(const FNiagaraEditApiLightweightDistributionRef& Distribution, FResolvedDistribution& OutResolved)
	{
		UObject* Owner = Distribution.Owner.Get();
		FString Error;
		if (!IsDistributionOwner(Owner))
		{
			Error = NotADistributionOwnerError(Owner);
		}
		else if (TryResolveDistribution(Distribution, OutResolved, Error))
		{
			return true;
		}
		RaiseError<void>(Error);
		return false;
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

	/** A float is exact only to 16777216, so integer distributions take the int32 setters only. */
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

	bool TryCheckBinding(const FResolvedDistribution& Resolved, const FNiagaraApiVariableDescriptor& UserParameter, FNiagaraVariableBase& OutParameter, FString& OutError)
	{
		if (!TryApplyMode(Resolved, ENiagaraDistributionMode::Binding, OutError))
		{
			return false;
		}
		const FNiagaraTypeDefinition BindingType = Resolved.Distribution->GetBindingTypeDef();
		if (!BindingType.IsValid())
		{
			OutError = FString::Printf(TEXT("'%s' has no bindable type."), *Resolved.Property->GetName());
			return false;
		}
		FNiagaraVariableBase Requested;
		if (!UserParameter.ToVariable(Requested, OutError))
		{
			return false;
		}
		if (Requested.GetType() != BindingType)
		{
			OutError = FString::Printf(TEXT("%s does not match this distribution, which binds a %s."), *UserParameter.ToDisplayString(), *BindingType.GetName());
			return false;
		}
		const UNiagaraSystem* OwningSystem = Resolved.Owner->GetTypedOuter<UNiagaraSystem>();
		if (!OwningSystem)
		{
			OutError = TEXT("That object does not belong to a system, so a binding cannot be resolved.");
			return false;
		}
		return TryValidateBinding(*OwningSystem, BindingType, Requested.GetName(), OutParameter, OutError);
	}

	/** An integer distribution has no channel array; Min and Max are its authored values. */
	void CommitIntValues(const FResolvedDistribution& Resolved, ENiagaraDistributionMode Mode, int32 Min, int32 Max)
	{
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
	}

	/** Writes ChannelConstantsAndRanges, the authored side, and regenerates the runtime values from it. */
	void CommitAuthoredValues(const FResolvedDistribution& Resolved, ENiagaraDistributionMode Mode, TArray<float>&& AuthoredChannels)
	{
		Resolved.Distribution->Mode = Mode;
		Resolved.Distribution->ChannelConstantsAndRanges = MoveTemp(AuthoredChannels);
		Resolved.Distribution->ChannelCurves.Reset();
		Resolved.Distribution->UpdateValuesFromDistribution();
	}

	template<typename TValue>
	FString FormatBound(TValue Value)
	{
		if constexpr (std::is_floating_point_v<TValue>)
		{
			return FString::SanitizeFloat(Value);
		}
		else
		{
			return LexToString(Value);
		}
	}

	/** Checks a range passed in whole: its mode, a resolvable binding, or finite ordered bounds inside Floor and Ceiling. */
	template<typename TRange, typename TValue>
	bool TryCheckRange(const UNiagaraStatelessEmitter& Emitter, const UStruct& OwnerStruct, FName PropertyName, const TRange& Range, const TRange* Current, TValue Floor, TValue Ceiling, FString& OutError)
	{
		if constexpr (std::is_base_of_v<FNiagaraDistributionBase, TRange>)
		{
			const FProperty* Property = FindFProperty<FProperty>(&OwnerStruct, PropertyName);
			if (!Range.AllowDistributionMode(Range.Mode, Property))
			{
				OutError = FString::Printf(TEXT("%s does not allow distribution mode %s."), *PropertyName.ToString(), *UEnum::GetValueAsString(Range.Mode));
				return false;
			}
		}
		if (Range.Mode == ENiagaraDistributionMode::Expression)
		{
			// The runtime reads expression trees unchecked, so a malformed one asserts; only an expression distribution already on the asset can be kept,
			// whole, since its bounds skip the checks below and are still read at build.
			if (!Current || !Current->IsExpression() || !TRange::StaticStruct()->CompareScriptStruct(Current, &Range, PPF_None))
			{
				OutError = FString::Printf(TEXT("%s is in Expression mode; a whole-struct write can keep that distribution unchanged but not set or change one."), *PropertyName.ToString());
				return false;
			}
			return true;
		}
		if (Range.Mode == ENiagaraDistributionMode::Binding)
		{
			// The runtime reads the binding at its own type, asserting if its size is not the distribution's.
			if (Range.ParameterBinding.GetType() != Range.GetBindingTypeDef())
			{
				OutError = FString::Printf(TEXT("%s binds a %s, but its ParameterBinding is a %s."), *PropertyName.ToString(), *Range.GetBindingTypeDef().GetName(), *Range.ParameterBinding.GetType().GetName());
				return false;
			}
			const UNiagaraSystem* System = Emitter.GetTypedOuter<UNiagaraSystem>();
			if (System && (Range.ParameterBinding.IsInNameSpace(FNiagaraConstants::SystemNamespaceString) || Range.ParameterBinding.IsInNameSpace(FNiagaraConstants::ParameterCollectionNamespaceString)))
			{
				if (!IsSystemOrCollectionParameter(*System, Range.ParameterBinding))
				{
					OutError = FString::Printf(TEXT("%s binds '%s', which is not a System attribute or parameter collection parameter of type %s."), *PropertyName.ToString(), *Range.ParameterBinding.GetName().ToString(), *Range.GetBindingTypeDef().GetName());
					return false;
				}
				return true;
			}
			FNiagaraVariableBase Parameter;
			FString BindingError;
			if (System && !TryValidateBinding(*System, Range.GetBindingTypeDef(), Range.ParameterBinding.GetName(), Parameter, BindingError))
			{
				OutError = FString::Printf(TEXT("%s: %s"), *PropertyName.ToString(), *BindingError);
				return false;
			}
			// The runtime looks the binding up by exact name, so a loose match would read the default.
			if (System && Range.ParameterBinding.GetName() != Parameter.GetName())
			{
				OutError = FString::Printf(TEXT("%s binds '%s'; use the parameter's exact name, '%s'."), *PropertyName.ToString(), *Range.ParameterBinding.GetName().ToString(), *Parameter.GetName().ToString());
				return false;
			}
			return true;
		}
		if constexpr (std::is_same_v<TRange, FNiagaraDistributionRangeInt>)
		{
			// The range reads Min alone for a constant, but the runtime draws between Min and Max.
			if (Range.Mode == ENiagaraDistributionMode::UniformConstant && Range.Min != Range.Max)
			{
				OutError = FString::Printf(TEXT("%s is a constant but has Min %d and Max %d; a constant needs them equal."), *PropertyName.ToString(), Range.Min, Range.Max);
				return false;
			}
		}
		const decltype(Range.CalculateRange()) Bounds = Range.CalculateRange();
		if constexpr (std::is_floating_point_v<TValue>)
		{
			if (!FMath::IsFinite(Bounds.Min) || !FMath::IsFinite(Bounds.Max))
			{
				OutError = FString::Printf(TEXT("%s must be finite; NaN and infinity slip past range comparisons."), *PropertyName.ToString());
				return false;
			}
		}
		if (Bounds.Min > Bounds.Max)
		{
			OutError = FString::Printf(TEXT("%s has Min %s above Max %s."), *PropertyName.ToString(), *FormatBound(Bounds.Min), *FormatBound(Bounds.Max));
			return false;
		}
		if (Bounds.Min < Floor || Bounds.Max > Ceiling)
		{
			const FString Limit = Ceiling == TNumericLimits<TValue>::Max() ? FString::Printf(TEXT("at least %s"), *FormatBound(Floor)) : FString::Printf(TEXT("within %s to %s"), *FormatBound(Floor), *FormatBound(Ceiling));
			OutError = FString::Printf(TEXT("%s is %s to %s; it must be %s."), *PropertyName.ToString(), *FormatBound(Bounds.Min), *FormatBound(Bounds.Max), *Limit);
			return false;
		}
		return true;
	}

	/** Rebuilds the runtime side from the authored side, refusing a caller who changed only the runtime side. */
	bool TryRederiveRange(FName PropertyName, FNiagaraDistributionRangeFloat& Range, FString& OutError)
	{
		// Too few authored values and the rebuild is skipped, which would make the comparison below vacuous.
		const int32 NeededValues = Range.IsConstant() ? 1 : (Range.IsRange() ? 2 : 0);
		if (Range.ChannelConstantsAndRanges.Num() < NeededValues)
		{
			OutError = FString::Printf(TEXT("%s is in %s mode but its ChannelConstantsAndRanges has %d of the %d values it needs."), *PropertyName.ToString(), *UEnum::GetDisplayValueAsText(Range.Mode).ToString(), Range.ChannelConstantsAndRanges.Num(), NeededValues);
			return false;
		}
		FNiagaraDistributionRangeFloat Rederived = Range;
		Rederived.UpdateValuesFromDistribution();
		const FNiagaraStatelessRangeFloat Given = Range.CalculateRange();
		const FNiagaraStatelessRangeFloat Derived = Rederived.CalculateRange();
		if (Given.Min != Derived.Min || Given.Max != Derived.Max)
		{
			OutError = FString::Printf(TEXT("%s has Min %g and Max %g, but its authored ChannelConstantsAndRanges give %g to %g. Write the authored values too."), *PropertyName.ToString(), Given.Min, Given.Max, Derived.Min, Derived.Max);
			return false;
		}
		Range = MoveTemp(Rederived);
		return true;
	}

	/** Current is the entry being overwritten, or null for a new one. */
	bool TryPrepareSpawnInfo(const UNiagaraStatelessEmitter& Emitter, FNiagaraStatelessSpawnInfo& SpawnInfo, const FNiagaraStatelessSpawnInfo* Current, FString& OutError)
	{
		const UStruct& Owner = *FNiagaraStatelessSpawnInfo::StaticStruct();
		return TryCheckRange(Emitter, Owner, GET_MEMBER_NAME_CHECKED(FNiagaraStatelessSpawnInfo, SpawnTime), SpawnInfo.SpawnTime, Current ? &Current->SpawnTime : nullptr, 0.0f, TNumericLimits<float>::Max(), OutError)
			&& TryCheckRange(Emitter, Owner, GET_MEMBER_NAME_CHECKED(FNiagaraStatelessSpawnInfo, Amount), SpawnInfo.Amount, Current ? &Current->Amount : nullptr, 0, TNumericLimits<int32>::Max(), OutError)
			&& TryCheckRange(Emitter, Owner, GET_MEMBER_NAME_CHECKED(FNiagaraStatelessSpawnInfo, Rate), SpawnInfo.Rate, Current ? &Current->Rate : nullptr, 0.0f, TNumericLimits<float>::Max(), OutError)
			&& TryCheckRange(Emitter, Owner, GET_MEMBER_NAME_CHECKED(FNiagaraStatelessSpawnInfo, SpawnProbability), SpawnInfo.SpawnProbability, Current ? &Current->SpawnProbability : nullptr, 0.0f, 1.0f, OutError)
			&& TryCheckRange(Emitter, Owner, GET_MEMBER_NAME_CHECKED(FNiagaraStatelessSpawnInfo, LoopCountLimit), SpawnInfo.LoopCountLimit, Current ? &Current->LoopCountLimit : nullptr, 1, TNumericLimits<int32>::Max(), OutError)
			&& TryRederiveRange(GET_MEMBER_NAME_CHECKED(FNiagaraStatelessSpawnInfo, SpawnTime), SpawnInfo.SpawnTime, OutError)
			&& TryRederiveRange(GET_MEMBER_NAME_CHECKED(FNiagaraStatelessSpawnInfo, Rate), SpawnInfo.Rate, OutError)
			&& TryRederiveRange(GET_MEMBER_NAME_CHECKED(FNiagaraStatelessSpawnInfo, SpawnProbability), SpawnInfo.SpawnProbability, OutError);
	}

	bool TryPrepareEmitterState(const UNiagaraStatelessEmitter& Emitter, FNiagaraEmitterStateData& State, FString& OutError)
	{
		const UStruct& Owner = *FNiagaraEmitterStateData::StaticStruct();
		if (State.LoopCount < 1)
		{
			OutError = TEXT("LoopCount must be at least 1.");
			return false;
		}
		const TArray<float> Culling = { State.MinDistance, State.MaxDistance, State.VisibilityCullDelay };
		if (!AllModesFinite(Culling, TEXT("MinDistance, MaxDistance and VisibilityCullDelay"), OutError))
		{
			return false;
		}
		const FNiagaraEmitterStateData& Current = Emitter.GetEmitterState();
		return TryCheckRange(Emitter, Owner, GET_MEMBER_NAME_CHECKED(FNiagaraEmitterStateData, LoopDuration), State.LoopDuration, &Current.LoopDuration, 0.0f, TNumericLimits<float>::Max(), OutError)
			&& TryCheckRange(Emitter, Owner, GET_MEMBER_NAME_CHECKED(FNiagaraEmitterStateData, LoopDelay), State.LoopDelay, &Current.LoopDelay, 0.0f, TNumericLimits<float>::Max(), OutError)
			&& TryRederiveRange(GET_MEMBER_NAME_CHECKED(FNiagaraEmitterStateData, LoopDuration), State.LoopDuration, OutError)
			&& TryRederiveRange(GET_MEMBER_NAME_CHECKED(FNiagaraEmitterStateData, LoopDelay), State.LoopDelay, OutError);
	}
}

FNiagaraEmitterHandle UNiagaraEditApiLightweight::AddLightweightEmitter(UNiagaraSystem* System, bool bShouldTransact)
{
	using namespace NiagaraEditApiLightweightPrivate;
	if (!System)
	{
		RaiseError<void>(TEXT("System is null."));
		return FNiagaraEmitterHandle();
	}
	if (!UE::Niagara::AssetOperations::CanAddEmitters(*System))
	{
		RaiseError<void>(FString::Printf(TEXT("'%s' has no system script source; create systems with NiagaraSystemFactoryNew."), *System->GetPathName()));
		return FNiagaraEmitterHandle();
	}
	const FGuid AddedEmitterHandleId = UE::Niagara::AssetOperations::AddStatelessEmitter(*System, NAME_None, bShouldTransact);
	const FNiagaraEmitterHandle* Added = FindHandle(*System, AddedEmitterHandleId);
	if (!Added)
	{
		RaiseError<void>(TEXT("The emitter handle was not registered on the system."));
		return FNiagaraEmitterHandle();
	}
	return *Added;
}

FNiagaraEmitterHandle UNiagaraEditApiLightweight::CopyEmitterHandle(UNiagaraSystem* SourceSystem, const FNiagaraEmitterHandle& SourceEmitterHandle, UNiagaraSystem* TargetSystem, bool bShouldTransact)
{
	using namespace NiagaraEditApiLightweightPrivate;
	if (!SourceSystem || !TargetSystem)
	{
		RaiseError<void>(TEXT("Source and target systems must both be valid."));
		return FNiagaraEmitterHandle();
	}
	FString Error;
	if (!UE::Niagara::EditApi::FindEmitterHandle(*SourceSystem, SourceEmitterHandle, Error))
	{
		RaiseError<void>(Error);
		return FNiagaraEmitterHandle();
	}
	if (!UE::Niagara::AssetOperations::CanAddEmitters(*TargetSystem))
	{
		RaiseError<void>(FString::Printf(TEXT("'%s' has no system script source; create systems with NiagaraSystemFactoryNew."), *TargetSystem->GetPathName()));
		return FNiagaraEmitterHandle();
	}
	const TArray<FGuid> NewEmitterHandleIds = UE::Niagara::AssetOperations::CopyEmitterHandles({ { SourceSystem, SourceEmitterHandle.GetId() } }, *TargetSystem, nullptr, bShouldTransact);
	const FNiagaraEmitterHandle* Copied = NewEmitterHandleIds.IsEmpty() ? nullptr : FindHandle(*TargetSystem, NewEmitterHandleIds[0]);
	if (!Copied)
	{
		RaiseError<void>(TEXT("The duplicated emitter handle was not registered on the target system."));
		return FNiagaraEmitterHandle();
	}
	return *Copied;
}

TArray<UNiagaraStatelessModule*> UNiagaraEditApiLightweight::GetModules(const UNiagaraStatelessEmitter* Emitter) const
{
	using namespace NiagaraEditApiLightweightPrivate;
	if (!Emitter)
	{
		RaiseError<void>(TEXT("Emitter is null. A lightweight handle's StatelessEmitter is one, such as AddLightweightEmitter returns."));
		return TArray<UNiagaraStatelessModule*>();
	}
	TArray<UNiagaraStatelessModule*> Modules;
	for (const TObjectPtr<UNiagaraStatelessModule>& Module : Emitter->GetModules())
	{
		// A module whose class was removed is null.
		if (Module)
		{
			Modules.Add(Module);
		}
	}
	return Modules;
}

bool UNiagaraEditApiLightweight::CanDisableModule(const UNiagaraStatelessModule* Module) const
{
	using namespace NiagaraEditApiLightweightPrivate;
	if (!Module)
	{
		RaiseError<void>(TEXT("Module is null."));
		return false;
	}
	return Module->CanDisableModule();
}

void UNiagaraEditApiLightweight::SetModuleEnabled(UNiagaraStatelessModule* Module, bool bEnabled, bool bShouldTransact)
{
	using namespace NiagaraEditApiLightweightPrivate;
	if (!Module)
	{
		RaiseError<void>(TEXT("Module is null."));
		return;
	}
	if (Module->IsModuleEnabled() == bEnabled)
	{
		return;
	}
	if (!Module->CanDisableModule())
	{
		RaiseError<void>(FString::Printf(TEXT("Module '%s' is mandatory for this template and cannot be toggled."), *GetModuleKey(*Module).ToString()));
		return;
	}
	UE::Niagara::AssetOperations::SetModuleEnabled(*Module, bEnabled, bShouldTransact);
}

void UNiagaraEditApiLightweight::RemoveModule(UNiagaraStatelessModule* Module, bool bShouldTransact)
{
	using namespace NiagaraEditApiLightweightPrivate;
	if (!Module)
	{
		RaiseError<void>(TEXT("Module is null."));
		return;
	}
	if (!Module->CanDisableModule())
	{
		RaiseError<void>(FString::Printf(TEXT("Module '%s' is mandatory for this template and cannot be removed."), *GetModuleKey(*Module).ToString()));
		return;
	}
	UE::Niagara::AssetOperations::RemoveModule(*Module, bShouldTransact);
}

FNiagaraEmitterStateData UNiagaraEditApiLightweight::GetEmitterState(const UNiagaraStatelessEmitter* Emitter) const
{
	using namespace NiagaraEditApiLightweightPrivate;
	if (!Emitter)
	{
		RaiseError<void>(TEXT("Emitter is null."));
		return FNiagaraEmitterStateData();
	}
	return Emitter->GetEmitterState();
}

void UNiagaraEditApiLightweight::SetEmitterState(UNiagaraStatelessEmitter* Emitter, const FNiagaraEmitterStateData& State, bool bShouldTransact)
{
	using namespace NiagaraEditApiLightweightPrivate;
	if (!Emitter)
	{
		RaiseError<void>(TEXT("Emitter is null."));
		return;
	}
	FNiagaraEmitterStateData NewState = State;
	FString Error;
	if (!TryPrepareEmitterState(*Emitter, NewState, Error))
	{
		RaiseError<void>(Error);
		return;
	}
	UE::Niagara::AssetOperations::SetEmitterState(*Emitter, NewState, bShouldTransact);
}

TArray<FNiagaraEditApiLightweightSpawnInfoId> UNiagaraEditApiLightweight::GetSpawnInfos(UNiagaraStatelessEmitter* Emitter) const
{
	using namespace NiagaraEditApiLightweightPrivate;
	if (!Emitter)
	{
		RaiseError<void>(TEXT("Emitter is null."));
		return TArray<FNiagaraEditApiLightweightSpawnInfoId>();
	}
	TArray<FNiagaraEditApiLightweightSpawnInfoId> SpawnInfoIds;
	for (int32 Index = 0; Index < Emitter->GetNumSpawnInfos(); ++Index)
	{
		SpawnInfoIds.Add({ Emitter, Emitter->GetSpawnInfoByIndex(Index)->SourceId });
	}
	return SpawnInfoIds;
}

FNiagaraStatelessSpawnInfo UNiagaraEditApiLightweight::GetSpawnInfo(const UNiagaraStatelessEmitter* Emitter, const FNiagaraEditApiLightweightSpawnInfoId& SpawnInfo) const
{
	using namespace NiagaraEditApiLightweightPrivate;
	if (!Emitter)
	{
		RaiseError<void>(TEXT("Emitter is null."));
		return FNiagaraStatelessSpawnInfo();
	}
	FString Error;
	const FNiagaraStatelessSpawnInfo* Found = ResolveSpawnInfo(*const_cast<UNiagaraStatelessEmitter*>(Emitter), SpawnInfo, Error);
	if (!Found)
	{
		RaiseError<void>(Error);
		return FNiagaraStatelessSpawnInfo();
	}
	return *Found;
}

FNiagaraEditApiLightweightSpawnInfoId UNiagaraEditApiLightweight::CreateSpawnInfo(UNiagaraStatelessEmitter* Emitter, const FNiagaraStatelessSpawnInfo& InitialValue, bool bShouldTransact)
{
	using namespace NiagaraEditApiLightweightPrivate;
	if (!Emitter)
	{
		RaiseError<void>(TEXT("Emitter is null."));
		return FNiagaraEditApiLightweightSpawnInfoId();
	}
	FNiagaraStatelessSpawnInfo NewValue = InitialValue;
	FString Error;
	if (!TryPrepareSpawnInfo(*Emitter, NewValue, nullptr, Error))
	{
		RaiseError<void>(Error);
		return FNiagaraEditApiLightweightSpawnInfoId();
	}
	return { Emitter, UE::Niagara::AssetOperations::CreateSpawnInfo(*Emitter, NewValue, bShouldTransact) };
}

void UNiagaraEditApiLightweight::SetSpawnInfo(UNiagaraStatelessEmitter* Emitter, const FNiagaraEditApiLightweightSpawnInfoId& SpawnInfo, const FNiagaraStatelessSpawnInfo& Value, bool bShouldTransact)
{
	using namespace NiagaraEditApiLightweightPrivate;
	if (!Emitter)
	{
		RaiseError<void>(TEXT("Emitter is null."));
		return;
	}
	FString Error;
	FNiagaraStatelessSpawnInfo* Target = ResolveSpawnInfo(*Emitter, SpawnInfo, Error);
	if (!Target)
	{
		RaiseError<void>(Error);
		return;
	}
	FNiagaraStatelessSpawnInfo NewValue = Value;
	if (!TryPrepareSpawnInfo(*Emitter, NewValue, Target, Error))
	{
		RaiseError<void>(Error);
		return;
	}
	UE::Niagara::AssetOperations::SetSpawnInfo(*Emitter, *Target, NewValue, bShouldTransact);
}

void UNiagaraEditApiLightweight::RemoveSpawnInfo(UNiagaraStatelessEmitter* Emitter, const FNiagaraEditApiLightweightSpawnInfoId& SpawnInfo, bool bShouldTransact)
{
	using namespace NiagaraEditApiLightweightPrivate;
	if (!Emitter)
	{
		RaiseError<void>(TEXT("Emitter is null."));
		return;
	}
	FString Error;
	if (!ResolveSpawnInfo(*Emitter, SpawnInfo, Error))
	{
		RaiseError<void>(Error);
		return;
	}
	UE::Niagara::AssetOperations::RemoveSpawnInfo(*Emitter, SpawnInfo.SourceId, bShouldTransact);
}

TArray<FNiagaraEditApiLightweightDistributionRef> UNiagaraEditApiLightweight::GetDistributions(UObject* Object) const
{
	using namespace NiagaraEditApiLightweightPrivate;
	// An empty list would read as a module with none.
	if (!IsDistributionOwner(Object))
	{
		RaiseError<void>(NotADistributionOwnerError(Object));
		return TArray<FNiagaraEditApiLightweightDistributionRef>();
	}
	return GatherDistributions(*Object);
}

FNiagaraEditApiDistributionInfo UNiagaraEditApiLightweight::GetDistribution(const FNiagaraEditApiLightweightDistributionRef& Distribution) const
{
	using namespace NiagaraEditApiLightweightPrivate;
	FNiagaraEditApiDistributionInfo Info;
	FResolvedDistribution Resolved;
	if (!ResolveOrRaise(Distribution, Resolved))
	{
		return Info;
	}
	Info.Distribution = Distribution;
	Info.NumChannels = Resolved.NumChannels;
	if (Resolved.IsInt())
	{
		const FNiagaraStatelessRangeInt Range = Resolved.IntDistribution->CalculateRange();
		Info.bIsInteger = true;
		Info.Mode = Resolved.IntDistribution->Mode;
		Info.IntValues = { Range.Min, Range.Max };
		Info.AddressMode = Resolved.IntDistribution->GetAddressMode();
		if (Resolved.IntDistribution->IsBinding())
		{
			Info.Binding = FNiagaraApiVariableDescriptor::FromVariable(FNiagaraVariableBase(FNiagaraTypeDefinition::GetIntDef(), Resolved.IntDistribution->ParameterBinding.GetName()));
		}
		Info.AllowedModes = { ENiagaraDistributionMode::UniformConstant, ENiagaraDistributionMode::UniformRange };
		Info.SettableModes = Info.AllowedModes;
		return Info;
	}
	Info.Mode = Resolved.Distribution->Mode;
	Info.FloatValues = Resolved.Distribution->ChannelConstantsAndRanges;
	Info.AddressMode = Resolved.Distribution->GetAddressMode();
	Info.InterpolationMode = Resolved.Distribution->GetInterpolationMode();
	// The name survives a switch to another mode, so it is reported only while bound.
	if (Resolved.Distribution->IsBinding())
	{
		Info.Binding = FNiagaraApiVariableDescriptor::FromVariable(FNiagaraVariableBase(Resolved.Distribution->GetBindingTypeDef(), Resolved.Distribution->ParameterBinding.GetName()));
	}
	Info.AllowedLookupValues = GetAllowedLookupValues(*Resolved.Property);
	// Only in a curve mode: the keys survive a switch to another mode, and reporting them regardless lets a client
	// consume the leftovers of whatever was authored before.
	if (Resolved.Distribution->IsCurve() || Resolved.Distribution->IsGradient())
	{
		// The editor keys channels independently, so report every channel's key times and each channel's value at each of them.
		TArray<float> KeyTimes;
		for (const FRichCurve& Curve : Resolved.Distribution->ChannelCurves)
		{
			for (const FRichCurveKey& Key : Curve.Keys)
			{
				KeyTimes.Add(Key.Time);
			}
		}
		KeyTimes.Sort();
		for (const float Time : KeyTimes)
		{
			// Exact, since the curve keeps keys however close they are.
			if (Info.CurveTimes.IsEmpty() || Info.CurveTimes.Last() != Time)
			{
				Info.CurveTimes.Add(Time);
			}
		}
		for (const float Time : Info.CurveTimes)
		{
			for (const FRichCurve& Curve : Resolved.Distribution->ChannelCurves)
			{
				Info.CurveValues.Add(Curve.Eval(Time));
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

void UNiagaraEditApiLightweight::SetDistributionConstant(const FNiagaraEditApiLightweightDistributionRef& Distribution, const TArray<float>& Value, bool bShouldTransact)
{
	using namespace NiagaraEditApiLightweightPrivate;
	FString Error;
	FResolvedDistribution Resolved;
	if (!ResolveOrRaise(Distribution, Resolved))
	{
		return;
	}
	if (RejectIntegerDistribution(Resolved, TEXT("SetIntDistributionConstant"), Error))
	{
		RaiseError<void>(Error);
		return;
	}
	const bool bUniform = Value.Num() == 1;
	const ENiagaraDistributionMode Mode = bUniform ? ENiagaraDistributionMode::UniformConstant : ENiagaraDistributionMode::NonUniformConstant;
	TArray<float> Authored;
	if (!AllModesFinite(Value, TEXT("Value"), Error)
		|| !TryExpandChannels(Value, Resolved.NumChannels, TEXT("Value"), Authored, Error) || !TryApplyMode(Resolved, Mode, Error))
	{
		RaiseError<void>(Error);
		return;
	}
	if (bUniform)
	{
		Authored.SetNum(1);
	}
	UE::Niagara::AssetOperations::EditDistribution(*Resolved.Owner, *Resolved.RootProperty, *Resolved.Property, LOCTEXT("SetConstantValueTransaction", "Set constant value"), [&Resolved, Mode, &Authored]() { CommitAuthoredValues(Resolved, Mode, MoveTemp(Authored)); }, bShouldTransact);
}

void UNiagaraEditApiLightweight::SetDistributionRange(const FNiagaraEditApiLightweightDistributionRef& Distribution, const TArray<float>& Min, const TArray<float>& Max, bool bShouldTransact)
{
	using namespace NiagaraEditApiLightweightPrivate;
	FString Error;
	FResolvedDistribution Resolved;
	if (!ResolveOrRaise(Distribution, Resolved))
	{
		return;
	}
	if (RejectIntegerDistribution(Resolved, TEXT("SetIntDistributionRange"), Error))
	{
		RaiseError<void>(Error);
		return;
	}
	const bool bUniform = Min.Num() == 1 && Max.Num() == 1;
	const ENiagaraDistributionMode Mode = bUniform ? ENiagaraDistributionMode::UniformRange : ENiagaraDistributionMode::NonUniformRange;
	TArray<float> ExpandedMin;
	TArray<float> ExpandedMax;
	if (!AllModesFinite(Min, TEXT("Min"), Error) || !AllModesFinite(Max, TEXT("Max"), Error)
		|| !TryExpandChannels(Min, Resolved.NumChannels, TEXT("Min"), ExpandedMin, Error) || !TryExpandChannels(Max, Resolved.NumChannels, TEXT("Max"), ExpandedMax, Error)
		|| !TryApplyMode(Resolved, Mode, Error))
	{
		RaiseError<void>(Error);
		return;
	}
	// Matching the spawn and loop setters, which reject this: a reversed range reads back inverted and is never meant.
	for (int32 Channel = 0; Channel < ExpandedMin.Num(); ++Channel)
	{
		if (ExpandedMin[Channel] > ExpandedMax[Channel])
		{
			RaiseError<void>(FString::Printf(TEXT("Min cannot exceed Max; channel %d is %g to %g."), Channel, ExpandedMin[Channel], ExpandedMax[Channel]));
			return;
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
	UE::Niagara::AssetOperations::EditDistribution(*Resolved.Owner, *Resolved.RootProperty, *Resolved.Property, LOCTEXT("SetRangeValueTransaction", "Set range value"), [&Resolved, Mode, &Authored]() { CommitAuthoredValues(Resolved, Mode, MoveTemp(Authored)); }, bShouldTransact);
}

TArray<FNiagaraApiVariableDescriptor> UNiagaraEditApiLightweight::GetUnresolvedBindings(const UNiagaraStatelessEmitter* Emitter) const
{
	using namespace NiagaraEditApiLightweightPrivate;
	if (!Emitter)
	{
		RaiseError<void>(TEXT("Emitter is null."));
		return TArray<FNiagaraApiVariableDescriptor>();
	}
	// An empty list would read as every binding resolving.
	const UNiagaraSystem* OwningSystem = Emitter->GetTypedOuter<UNiagaraSystem>();
	if (!OwningSystem)
	{
		RaiseError<void>(FString::Printf(TEXT("'%s' does not belong to a system, so there are no user parameters to resolve against."), *Emitter->GetName()));
		return TArray<FNiagaraApiVariableDescriptor>();
	}
	TArray<FNiagaraVariableBase> Unresolved;
	const FNiagaraParameterStore& UserParameters = OwningSystem->GetExposedParameters();
	// Every serialized reference, so expression and plain module bindings count as well as bound distributions; the runtime matches name and type exactly.
	const TFunction<void(const FNiagaraParameterReference&)> CollectUnresolved = [&UserParameters, &Unresolved](const FNiagaraParameterReference& Reference)
	{
		const FNiagaraVariableBase& Parameter = Reference.Parameter;
		if (Parameter.GetType().IsValid() && Parameter.IsInNameSpace(FNiagaraConstants::UserNamespaceString) && UserParameters.IndexOf(Parameter) == INDEX_NONE)
		{
			Unresolved.AddUnique(Parameter);
		}
	};
	UNiagaraStatelessEmitter& MutableEmitter = *const_cast<UNiagaraStatelessEmitter*>(Emitter);
	// The walk doesn't follow sub-objects, so modules are walked separately; one whose class was removed is null.
	FNiagaraParameterReferenceWalk::ForEachReference(&MutableEmitter, CollectUnresolved);
	for (UNiagaraStatelessModule* Module : MutableEmitter.GetModules())
	{
		if (Module != nullptr)
		{
			FNiagaraParameterReferenceWalk::ForEachReference(Module, CollectUnresolved);
		}
	}
	TArray<FNiagaraApiVariableDescriptor> Descriptors;
	for (const FNiagaraVariableBase& Binding : Unresolved)
	{
		Descriptors.Add(FNiagaraApiVariableDescriptor::FromVariable(Binding));
	}
	return Descriptors;
}

void UNiagaraEditApiLightweight::SetIntDistributionConstant(const FNiagaraEditApiLightweightDistributionRef& Distribution, int32 Value, bool bShouldTransact)
{
	SetIntDistributionRange(Distribution, Value, Value, bShouldTransact);
}

void UNiagaraEditApiLightweight::SetIntDistributionRange(const FNiagaraEditApiLightweightDistributionRef& Distribution, int32 Min, int32 Max, bool bShouldTransact)
{
	using namespace NiagaraEditApiLightweightPrivate;
	FString Error;
	FResolvedDistribution Resolved;
	if (!ResolveOrRaise(Distribution, Resolved))
	{
		return;
	}
	if (!Resolved.IsInt())
	{
		RaiseError<void>(FString::Printf(TEXT("'%s' is not an integer distribution; use SetDistributionConstant or SetDistributionRange."), *Distribution.ToDisplayString()));
		return;
	}
	if (Min > Max)
	{
		RaiseError<void>(FString::Printf(TEXT("Min cannot exceed Max; got %d to %d."), Min, Max));
		return;
	}
	const ENiagaraDistributionMode Mode = Min == Max ? ENiagaraDistributionMode::UniformConstant : ENiagaraDistributionMode::UniformRange;
	if (!TryApplyMode(Resolved, Mode, Error))
	{
		RaiseError<void>(Error);
		return;
	}
	const FText Action = Min == Max ? LOCTEXT("SetConstantValueTransaction", "Set constant value") : LOCTEXT("SetRangeValueTransaction", "Set range value");
	UE::Niagara::AssetOperations::EditDistribution(*Resolved.Owner, *Resolved.RootProperty, *Resolved.Property, Action, [&Resolved, Mode, Min, Max]() { CommitIntValues(Resolved, Mode, Min, Max); }, bShouldTransact);
}

void UNiagaraEditApiLightweight::SetDistributionArray(const FNiagaraEditApiLightweightDistributionRef& Distribution, const TArray<float>& Values, FName LookupValue, ENiagaraDistributionAddressMode AddressMode, ENiagaraDistributionInterpolationMode InterpolationMode, bool bShouldTransact)
{
	using namespace NiagaraEditApiLightweightPrivate;
	FString Error;
	FResolvedDistribution Resolved;
	if (!ResolveOrRaise(Distribution, Resolved))
	{
		return;
	}
	if (!TryApplyMode(Resolved, ENiagaraDistributionMode::Array, Error) || !AllModesFinite(Values, TEXT("Values"), Error))
	{
		RaiseError<void>(Error);
		return;
	}
	if (Values.Num() == 0 || (Values.Num() % Resolved.NumChannels) != 0)
	{
		RaiseError<void>(FString::Printf(TEXT("Values must be a non-empty multiple of %d (one entry per %d channels), got %d."), Resolved.NumChannels, Resolved.NumChannels, Values.Num()));
		return;
	}
	uint8 ResolvedLookup = Resolved.Distribution->GetLookupValueMode();
	if (!LookupValue.IsNone() && !TryResolveLookupValue(*Resolved.Property, LookupValue, ResolvedLookup, Error))
	{
		RaiseError<void>(Error);
		return;
	}
	UE::Niagara::AssetOperations::EditDistribution(*Resolved.Owner, *Resolved.RootProperty, *Resolved.Property, LOCTEXT("SetArrayValueTransaction", "Set array value"),
		[&Resolved, AddressMode, InterpolationMode, ResolvedLookup, &Values]()
		{
			Resolved.Distribution->SetAddressMode(AddressMode);
			Resolved.Distribution->SetInterpolationMode(InterpolationMode);
			Resolved.Distribution->SetLookupValueMode(ResolvedLookup);
			CommitAuthoredValues(Resolved, ENiagaraDistributionMode::Array, TArray<float>(Values));
		},
		bShouldTransact
	);
}

void UNiagaraEditApiLightweight::SetDistributionCurve(const FNiagaraEditApiLightweightDistributionRef& Distribution, const TArray<float>& Times, const TArray<float>& Values, FName LookupValue, bool bShouldTransact)
{
	using namespace NiagaraEditApiLightweightPrivate;
	FString Error;
	FResolvedDistribution Resolved;
	if (!ResolveOrRaise(Distribution, Resolved))
	{
		return;
	}
	if (Times.Num() < 2)
	{
		RaiseError<void>(TEXT("A curve needs at least two keys."));
		return;
	}
	if (!AllModesFinite(Times, TEXT("Times"), Error) || !AllModesFinite(Values, TEXT("Values"), Error))
	{
		RaiseError<void>(Error);
		return;
	}
	const bool bUniform = Values.Num() == Times.Num();
	if (!bUniform && Values.Num() != Times.Num() * Resolved.NumChannels)
	{
		RaiseError<void>(FString::Printf(TEXT("Values must hold either %d entries, one per time, or %d, which is %d channels per time. Got %d."), Times.Num(), Times.Num() * Resolved.NumChannels, Resolved.NumChannels, Values.Num()));
		return;
	}
	for (int32 Index = 1; Index < Times.Num(); ++Index)
	{
		if (Times[Index] <= Times[Index - 1])
		{
			RaiseError<void>(TEXT("Curve times must increase."));
			return;
		}
	}
	const ENiagaraDistributionMode Mode = bUniform ? ENiagaraDistributionMode::UniformCurve : ENiagaraDistributionMode::NonUniformCurve;
	if (!TryApplyMode(Resolved, Mode, Error))
	{
		RaiseError<void>(Error);
		return;
	}
	uint8 ResolvedLookup = Resolved.Distribution->GetLookupValueMode();
	if (!LookupValue.IsNone() && !TryResolveLookupValue(*Resolved.Property, LookupValue, ResolvedLookup, Error))
	{
		RaiseError<void>(Error);
		return;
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
	UE::Niagara::AssetOperations::EditDistribution(*Resolved.Owner, *Resolved.RootProperty, *Resolved.Property, LOCTEXT("SetCurveValueTransaction", "Set curve value"),
		[&Resolved, ResolvedLookup, Mode, &Curves]()
		{
			Resolved.Distribution->SetLookupValueMode(ResolvedLookup);
			Resolved.Distribution->Mode = Mode;
			Resolved.Distribution->ChannelConstantsAndRanges.Reset();
			Resolved.Distribution->ChannelCurves = MoveTemp(Curves);
			Resolved.Distribution->UpdateValuesFromDistribution();
		},
		bShouldTransact
	);
}

FNiagaraEditApiLightweightBindingCheck UNiagaraEditApiLightweight::CanBindDistribution(const FNiagaraEditApiLightweightDistributionRef& Distribution, const FNiagaraApiVariableDescriptor& UserParameter) const
{
	using namespace NiagaraEditApiLightweightPrivate;
	FNiagaraEditApiLightweightBindingCheck Check;
	FResolvedDistribution Resolved;
	if (!ResolveOrRaise(Distribution, Resolved))
	{
		return Check;
	}
	FNiagaraVariableBase Parameter;
	Check.bCanBind = TryCheckBinding(Resolved, UserParameter, Parameter, Check.Reason);
	return Check;
}

void UNiagaraEditApiLightweight::SetDistributionBinding(const FNiagaraEditApiLightweightDistributionRef& Distribution, const FNiagaraApiVariableDescriptor& UserParameter, bool bShouldTransact)
{
	using namespace NiagaraEditApiLightweightPrivate;
	FResolvedDistribution Resolved;
	if (!ResolveOrRaise(Distribution, Resolved))
	{
		return;
	}
	// CanBindDistribution's check, so a preflight gives the same answer.
	FNiagaraVariableBase Parameter;
	FString Error;
	if (!TryCheckBinding(Resolved, UserParameter, Parameter, Error))
	{
		RaiseError<void>(Error);
		return;
	}
	UE::Niagara::AssetOperations::EditDistribution(*Resolved.Owner, *Resolved.RootProperty, *Resolved.Property, LOCTEXT("SetBindingTransaction", "Set binding"),
		[&Resolved, &Parameter]()
		{
			Resolved.Distribution->Mode = ENiagaraDistributionMode::Binding;
			Resolved.Distribution->ParameterBinding = Parameter;
		},
		bShouldTransact
	);
}

#undef LOCTEXT_NAMESPACE
