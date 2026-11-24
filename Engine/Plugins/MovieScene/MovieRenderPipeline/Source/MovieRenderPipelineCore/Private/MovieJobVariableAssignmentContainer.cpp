// Copyright Epic Games, Inc. All Rights Reserved.

#include "MovieJobVariableAssignmentContainer.h"

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Graph/MovieGraphCommon.h"
#include "Graph/MovieGraphConfig.h"
#include "Hash/xxhash.h"
#include "Misc/ScopeExit.h"

// The prefix for property descriptions that are in charge of variable assignment EditCondition enable/disable state

#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieJobVariableAssignmentContainer)
static const TCHAR* EditConditionPrefix = TEXT("bOverride_");

namespace UE::MovieGraph::Private::VariableAssignmentContainer
{
	// The descs of a variable override get IDs derived from the variable's GUID rather than random ones. That way every container for a
	// graph builds identical descs and they all share one property bag struct, which is what allows several containers to be edited at once.
	FGuid MakeValueDescId(const FGuid& InVariableGuid)
	{
		return InVariableGuid;
	}

	FGuid MakeOverrideToggleDescId(const FGuid& InVariableGuid)
	{
		static const FGuid OverrideToggleSalt(0x6A1C3E52, 0x9B4D47F0, 0x8E21C7D5, 0x3F90B6A4);
		return FGuid::Combine(InVariableGuid, OverrideToggleSalt);
	}

#if WITH_EDITOR
	bool IsOverrideToggleDesc(const FPropertyBagPropertyDesc& InDesc)
	{
		// Identified by the metadata every version has given toggle descs rather than by the name prefix, since graph variables can be
		// given any name, including one that looks like a toggle's
		return InDesc.HasMetaData("InlineEditConditionToggle");
	}

	/**
	 * Hashes everything about the variables that the generated descs are built from (see GenerateVariableOverride()), in order. Strings are
	 * hashed case-sensitively, like the bag struct lookup.
	 */
	uint64 CalcVariablesHash(const TConstArrayView<UMovieGraphVariable*> InVariables)
	{
		FXxHash64Builder HashBuilder;
		auto AppendString = [&HashBuilder](const FString& InString)
		{
			const int32 Length = InString.Len();
			HashBuilder.Update(&Length, sizeof(Length));
			HashBuilder.Update(*InString, Length * sizeof(TCHAR));
		};

		for (const UMovieGraphVariable* Variable : InVariables)
		{
			const FGuid& Guid = Variable->GetGuid();
			const EMovieGraphValueType ValueType = Variable->GetValueType();
			const UObject* ValueTypeObject = Variable->GetValueTypeObject();
			const EMovieGraphContainerType ContainerType = Variable->GetValueContainerType();
			HashBuilder.Update(&Guid, sizeof(Guid));
			HashBuilder.Update(&ValueType, sizeof(ValueType));
			HashBuilder.Update(&ValueTypeObject, sizeof(ValueTypeObject));
			HashBuilder.Update(&ContainerType, sizeof(ContainerType));
			AppendString(Variable->GetMemberName());
			AppendString(Variable->Description);
			AppendString(Variable->GetCategory());
		}

		return HashBuilder.Finalize().Hash;
	}
#endif	// WITH_EDITOR
}

void UMovieJobVariableAssignmentContainer::PostLoad()
{
	Super::PostLoad();

	// Containers saved before they were created as transactional need the flag for their edits to be undoable
	SetFlags(RF_Transactional);
}

void UMovieJobVariableAssignmentContainer::SetGraphConfig(const TSoftObjectPtr<UMovieGraphConfig>& InGraphConfig)
{
	GraphPreset = InGraphConfig;
}

TSoftObjectPtr<UMovieGraphConfig> UMovieJobVariableAssignmentContainer::GetGraphConfig() const
{
	return GraphPreset;
}

uint32 UMovieJobVariableAssignmentContainer::GetNumAssignments() const
{
	uint32 NumAssignments = 0;
	
	if (const UPropertyBag* PropertyBag = Value.GetPropertyBagStruct())
	{
		// Only count the descs that aren't in charge of the enable/disable state of a variable assignment
		for (const FPropertyBagPropertyDesc& Desc : PropertyBag->GetPropertyDescs())
		{
			if (!Desc.Name.ToString().StartsWith(EditConditionPrefix))
			{
				NumAssignments++;
			}
		}
	}

	return NumAssignments;
}

const UPropertyBag* UMovieJobVariableAssignmentContainer::GetPropertyBagStruct() const
{
	return Value.GetPropertyBagStruct();
}

bool UMovieJobVariableAssignmentContainer::GetValueBool(const UMovieGraphVariable* InGraphVariable, bool& bOutValue) const
{
	TValueOrError<bool, EPropertyBagResult> Result = Value.GetValueBool(ConvertVariableToInternalName(InGraphVariable));
	return UE::MovieGraph::Private::GetOptionalValue<bool>(Result, bOutValue);
}

bool UMovieJobVariableAssignmentContainer::GetValueByte(const UMovieGraphVariable* InGraphVariable, uint8& OutValue) const
{
	TValueOrError<uint8, EPropertyBagResult> Result = Value.GetValueByte(ConvertVariableToInternalName(InGraphVariable));
	return UE::MovieGraph::Private::GetOptionalValue<uint8>(Result, OutValue);
}

bool UMovieJobVariableAssignmentContainer::GetValueInt32(const UMovieGraphVariable* InGraphVariable, int32& OutValue) const
{
	TValueOrError<int32, EPropertyBagResult> Result = Value.GetValueInt32(ConvertVariableToInternalName(InGraphVariable));
	return UE::MovieGraph::Private::GetOptionalValue<int32>(Result, OutValue);
}

bool UMovieJobVariableAssignmentContainer::GetValueInt64(const UMovieGraphVariable* InGraphVariable, int64& OutValue) const
{
	TValueOrError<int64, EPropertyBagResult> Result = Value.GetValueInt64(ConvertVariableToInternalName(InGraphVariable));
	return UE::MovieGraph::Private::GetOptionalValue<int64>(Result, OutValue);
}

bool UMovieJobVariableAssignmentContainer::GetValueFloat(const UMovieGraphVariable* InGraphVariable, float& OutValue) const
{
	TValueOrError<float, EPropertyBagResult> Result = Value.GetValueFloat(ConvertVariableToInternalName(InGraphVariable));
	return UE::MovieGraph::Private::GetOptionalValue<float>(Result, OutValue);
}

bool UMovieJobVariableAssignmentContainer::GetValueDouble(const UMovieGraphVariable* InGraphVariable, double& OutValue) const
{
	TValueOrError<double, EPropertyBagResult> Result = Value.GetValueDouble(ConvertVariableToInternalName(InGraphVariable));
	return UE::MovieGraph::Private::GetOptionalValue<double>(Result, OutValue);
}

bool UMovieJobVariableAssignmentContainer::GetValueName(const UMovieGraphVariable* InGraphVariable, FName& OutValue) const
{
	TValueOrError<FName, EPropertyBagResult> Result = Value.GetValueName(ConvertVariableToInternalName(InGraphVariable));
	return UE::MovieGraph::Private::GetOptionalValue<FName>(Result, OutValue);
}

bool UMovieJobVariableAssignmentContainer::GetValueString(const UMovieGraphVariable* InGraphVariable, FString& OutValue) const
{
	TValueOrError<FString, EPropertyBagResult> Result = Value.GetValueString(ConvertVariableToInternalName(InGraphVariable));
	return UE::MovieGraph::Private::GetOptionalValue<FString>(Result, OutValue);
}

bool UMovieJobVariableAssignmentContainer::GetValueText(const UMovieGraphVariable* InGraphVariable, FText& OutValue) const
{
	TValueOrError<FText, EPropertyBagResult> Result = Value.GetValueText(ConvertVariableToInternalName(InGraphVariable));
	return UE::MovieGraph::Private::GetOptionalValue<FText>(Result, OutValue);
}

bool UMovieJobVariableAssignmentContainer::GetValueEnum(const UMovieGraphVariable* InGraphVariable, uint8& OutValue, const UEnum* RequestedEnum) const
{
	TValueOrError<uint8, EPropertyBagResult> Result = Value.GetValueEnum(ConvertVariableToInternalName(InGraphVariable), RequestedEnum);
	return UE::MovieGraph::Private::GetOptionalValue<uint8>(Result, OutValue);
}

bool UMovieJobVariableAssignmentContainer::GetValueStruct(const UMovieGraphVariable* InGraphVariable, FStructView& OutValue, const UScriptStruct* RequestedStruct) const
{
	TValueOrError<FStructView, EPropertyBagResult> Result = Value.GetValueStruct(ConvertVariableToInternalName(InGraphVariable), RequestedStruct);
	return UE::MovieGraph::Private::GetOptionalValue<FStructView>(Result, OutValue);
}

bool UMovieJobVariableAssignmentContainer::GetValueObject(const UMovieGraphVariable* InGraphVariable, UObject*& OutValue, const UClass* RequestedClass) const
{
	TValueOrError<UObject*, EPropertyBagResult> Result = Value.GetValueObject(ConvertVariableToInternalName(InGraphVariable), RequestedClass);
	return UE::MovieGraph::Private::GetOptionalValue<UObject*>(Result, OutValue);
}

bool UMovieJobVariableAssignmentContainer::GetValueClass(const UMovieGraphVariable* InGraphVariable, UClass*& OutValue) const
{
	TValueOrError<UClass*, EPropertyBagResult> Result = Value.GetValueClass(ConvertVariableToInternalName(InGraphVariable));
	return UE::MovieGraph::Private::GetOptionalValue<UClass*>(Result, OutValue);
}

FString UMovieJobVariableAssignmentContainer::GetValueSerializedString(const UMovieGraphVariable* InGraphVariable)
{
	TValueOrError<FString, EPropertyBagResult> Result = Value.GetValueSerializedString(ConvertVariableToInternalName(InGraphVariable));
	FString ResultString;
	UE::MovieGraph::Private::GetOptionalValue<FString>(Result, ResultString);
	return ResultString;
}

bool UMovieJobVariableAssignmentContainer::SetValueBool(const UMovieGraphVariable* InGraphVariable, const bool bInValue)
{
	return Value.SetValueBool(ConvertVariableToInternalName(InGraphVariable), bInValue) == EPropertyBagResult::Success;
}

bool UMovieJobVariableAssignmentContainer::SetValueByte(const UMovieGraphVariable* InGraphVariable, const uint8 InValue)
{
	return Value.SetValueByte(ConvertVariableToInternalName(InGraphVariable), InValue) == EPropertyBagResult::Success;
}

bool UMovieJobVariableAssignmentContainer::SetValueInt32(const UMovieGraphVariable* InGraphVariable, const int32 InValue)
{
	return Value.SetValueInt32(ConvertVariableToInternalName(InGraphVariable), InValue) == EPropertyBagResult::Success;
}

bool UMovieJobVariableAssignmentContainer::SetValueInt64(const UMovieGraphVariable* InGraphVariable, const int64 InValue)
{
	return Value.SetValueInt64(ConvertVariableToInternalName(InGraphVariable), InValue) == EPropertyBagResult::Success;
}

bool UMovieJobVariableAssignmentContainer::SetValueFloat(const UMovieGraphVariable* InGraphVariable, const float InValue)
{
	return Value.SetValueFloat(ConvertVariableToInternalName(InGraphVariable), InValue) == EPropertyBagResult::Success;
}

bool UMovieJobVariableAssignmentContainer::SetValueDouble(const UMovieGraphVariable* InGraphVariable, const double InValue)
{
	return Value.SetValueDouble(ConvertVariableToInternalName(InGraphVariable), InValue) == EPropertyBagResult::Success;
}

bool UMovieJobVariableAssignmentContainer::SetValueName(const UMovieGraphVariable* InGraphVariable, const FName InValue)
{
	return Value.SetValueName(ConvertVariableToInternalName(InGraphVariable), InValue) == EPropertyBagResult::Success;
}

bool UMovieJobVariableAssignmentContainer::SetValueString(const UMovieGraphVariable* InGraphVariable, const FString& InValue)
{
	return Value.SetValueString(ConvertVariableToInternalName(InGraphVariable), InValue) == EPropertyBagResult::Success;
}

bool UMovieJobVariableAssignmentContainer::SetValueText(const UMovieGraphVariable* InGraphVariable, const FText& InValue)
{
	return Value.SetValueText(ConvertVariableToInternalName(InGraphVariable), InValue) == EPropertyBagResult::Success;
}

bool UMovieJobVariableAssignmentContainer::SetValueEnum(const UMovieGraphVariable* InGraphVariable, const uint8 InValue, const UEnum* Enum)
{
	return Value.SetValueEnum(ConvertVariableToInternalName(InGraphVariable), InValue, Enum) == EPropertyBagResult::Success;
}

bool UMovieJobVariableAssignmentContainer::SetValueStruct(const UMovieGraphVariable* InGraphVariable, FConstStructView InValue)
{
	return Value.SetValueStruct(ConvertVariableToInternalName(InGraphVariable), InValue) == EPropertyBagResult::Success;
}

bool UMovieJobVariableAssignmentContainer::SetValueObject(const UMovieGraphVariable* InGraphVariable, UObject* InValue)
{
	return Value.SetValueObject(ConvertVariableToInternalName(InGraphVariable), InValue) == EPropertyBagResult::Success;
}

bool UMovieJobVariableAssignmentContainer::SetValueClass(const UMovieGraphVariable* InGraphVariable, UClass* InValue)
{
	return Value.SetValueClass(ConvertVariableToInternalName(InGraphVariable), InValue) == EPropertyBagResult::Success;
}

bool UMovieJobVariableAssignmentContainer::SetValueSerializedString(const UMovieGraphVariable* InGraphVariable, const FString& NewValue)
{
	return Value.SetValueSerializedString(ConvertVariableToInternalName(InGraphVariable), NewValue) == EPropertyBagResult::Success;
}

EMovieGraphValueType UMovieJobVariableAssignmentContainer::GetValueType(const UMovieGraphVariable* InGraphVariable) const
{
	if (const FPropertyBagPropertyDesc* Desc = Value.FindPropertyDescByName(ConvertVariableToInternalName(InGraphVariable)))
	{
		return static_cast<EMovieGraphValueType>(Desc->ValueType);
	}

	return EMovieGraphValueType::None;
}

const UObject* UMovieJobVariableAssignmentContainer::GetValueTypeObject(const UMovieGraphVariable* InGraphVariable) const
{
	if (const FPropertyBagPropertyDesc* Desc = Value.FindPropertyDescByName(ConvertVariableToInternalName(InGraphVariable)))
	{
		return Desc->ValueTypeObject;
	}
	
	return nullptr;
}

EMovieGraphContainerType UMovieJobVariableAssignmentContainer::GetValueContainerType(const UMovieGraphVariable* InGraphVariable) const
{
	if (const FPropertyBagPropertyDesc* Desc = Value.FindPropertyDescByName(ConvertVariableToInternalName(InGraphVariable)))
	{
		return static_cast<EMovieGraphContainerType>(Desc->ContainerTypes.GetFirstContainerType());
	}

	return EMovieGraphContainerType::None;
}

bool UMovieJobVariableAssignmentContainer::GetValueContainer(const UMovieGraphVariable* InGraphVariable, TObjectPtr<UMovieGraphValueContainer>& OutValueContainer)
{
	const FName PropertyName = ConvertVariableToInternalName(InGraphVariable);
	if (const FPropertyBagPropertyDesc* Desc = Value.FindPropertyDescByName(PropertyName))
	{
		// TODO: This object allocation is unfortunate -- it would be nice to find a way to avoid it
		OutValueContainer = NewObject<UMovieGraphValueContainer>();
		OutValueContainer->SetFromDesc(Desc, GetValueSerializedString(InGraphVariable));
		return true;
	}

	return false;
}

bool UMovieJobVariableAssignmentContainer::FindOrGenerateVariableOverride(
	const UMovieGraphVariable* InGraphVariable, FPropertyBagPropertyDesc* OutPropDesc, FPropertyBagPropertyDesc* OutEditConditionPropDesc, bool bGenerateIfNotExists)
{
	if (InGraphVariable)
	{
		if (const FPropertyBagPropertyDesc* Desc = Value.FindPropertyDescByName(FName(InGraphVariable->GetMemberName())))
		{
			if (OutPropDesc)
			{
				*OutPropDesc = *Desc;
			}

			if (OutEditConditionPropDesc)
			{
				const FString EditCondPropName = FString::Format(TEXT("{0}{1}"), {EditConditionPrefix, Desc->ID.ToString()});
				if (const FPropertyBagPropertyDesc* EditCondPropDesc = Value.FindPropertyDescByName(FName(EditCondPropName)))
				{
					*OutEditConditionPropDesc = *EditCondPropDesc;
				}
			}
			
			return true;
		}

		// Didn't find an existing one; add a new assignment
		if (bGenerateIfNotExists)
		{
			return GenerateVariableOverride(InGraphVariable, OutPropDesc, OutEditConditionPropDesc);
		}
	}

	return false;
}

bool UMovieJobVariableAssignmentContainer::GenerateVariableOverride(const UMovieGraphVariable* InGraphVariable,
	FPropertyBagPropertyDesc* OutPropDesc, FPropertyBagPropertyDesc* OutEditConditionPropDesc)
{
	// Create the description for the variable override
	FPropertyBagPropertyDesc NewProperty = FPropertyBagPropertyDesc();
	NewProperty.ValueType = static_cast<EPropertyBagPropertyType>(InGraphVariable->GetValueType());
	NewProperty.ValueTypeObject = InGraphVariable->GetValueTypeObject();
	NewProperty.ContainerTypes = { static_cast<EPropertyBagContainerType>(InGraphVariable->GetValueContainerType()) };
	NewProperty.Name = FName(InGraphVariable->GetMemberName());
	NewProperty.ID = UE::MovieGraph::Private::VariableAssignmentContainer::MakeValueDescId(InGraphVariable->GetGuid());
#if WITH_EDITOR
	NewProperty.MetaData.Add(FPropertyBagPropertyDescMetaData(VariableGuidMetaDataKey, InGraphVariable->GetGuid().ToString()));
	NewProperty.MetaData.Add(FPropertyBagPropertyDescMetaData(ToolTipMetaDataKey, InGraphVariable->Description));
	NewProperty.MetaData.Add(FPropertyBagPropertyDescMetaData(CategoryMetaDataKey, InGraphVariable->GetCategory()));
	NewProperty.MetaData.Add(FPropertyBagPropertyDescMetaData(EnableCategoriesMetaDataKey, FString()));
	NewProperty.MetaData.Add(FPropertyBagPropertyDescMetaData(DisplayNameMetaDataKey, InGraphVariable->GetMemberName()));	// Display the raw variable name, not the "friendly" name
#endif

	// Track a separate EditCondition property that can enable/disable the above property. Since the variable can be
	// renamed, base this property's name on the guid rather than the desc name.
	const FString EditCondPropName = FString::Format(TEXT("{0}{1}"), {EditConditionPrefix, NewProperty.ID.ToString()});
	FPropertyBagPropertyDesc NewPropertyEditCondition = FPropertyBagPropertyDesc(FName(EditCondPropName), EPropertyBagPropertyType::Bool);
	NewPropertyEditCondition.ID = UE::MovieGraph::Private::VariableAssignmentContainer::MakeOverrideToggleDescId(InGraphVariable->GetGuid());
#if WITH_EDITOR
	NewPropertyEditCondition.MetaData.Add(FPropertyBagPropertyDescMetaData(VariableGuidMetaDataKey, InGraphVariable->GetGuid().ToString()));
#endif

#if WITH_EDITOR
	NewPropertyEditCondition.MetaData.Add(FPropertyBagPropertyDescMetaData("InlineEditConditionToggle", "true"));
	NewProperty.MetaData.Add(FPropertyBagPropertyDescMetaData("EditCondition", EditCondPropName));
#endif

	*OutPropDesc = NewProperty;
	*OutEditConditionPropDesc = NewPropertyEditCondition;
	
	return true;
}

#if WITH_EDITOR
void UMovieJobVariableAssignmentContainer::UpdateGraphVariableOverrides(const bool bExcludeJobOnlyVariables)
{
	using namespace UE::MovieGraph::Private::VariableAssignmentContainer;

	auto GetVariableGuidFromDesc = [](const FPropertyBagPropertyDesc& Desc) -> FGuid
	{
		const FPropertyBagPropertyDescMetaData* Meta = Desc.MetaData.FindByPredicate([](const FPropertyBagPropertyDescMetaData& MetaData)
		{
			return MetaData.Key == VariableGuidMetaDataKey;
		});

		if (Meta)
		{
			FGuid VariableGUID;
			if (FGuid::Parse(Meta->Value, VariableGUID))
			{
				return VariableGUID;
			}
		}

		return FGuid();
	};

	UMovieGraphConfig* LoadedPreset = GraphPreset.LoadSynchronous();
	if (!LoadedPreset)
	{
		return;
	}

	// The set of graph variables this container should track overrides for. Variables not exposed as overrides are internal
	// to the graph, so they never get an override in any container. When the container holds a shot's override of a
	// higher-level (job) graph, variables restricted to the job level are excluded too, so they aren't presented as shot
	// overrides. Excluding variables here also drops any override that was previously stored for them.
	TArray<UMovieGraphVariable*> GraphVariables = LoadedPreset->GetVariables();
	GraphVariables.RemoveAll([bExcludeJobOnlyVariables](const UMovieGraphVariable* Variable)
	{
		return !Variable || !Variable->IsExposedAsOverride() || (bExcludeJobOnlyVariables && Variable->IsRestrictedToJob());
	});

	// Assignments are fetched far more often than a graph's variables change. If neither the variables nor the bag have changed since the
	// last update, the bag is still up to date, without building the descs to check.
	const uint64 VariablesHash = CalcVariablesHash(GraphVariables);
	const UPropertyBag* PropertyBag = Value.GetPropertyBagStruct();
	if (PropertyBag && (UpToDateBagStruct.Get() == PropertyBag) && (UpToDateVariablesHash == VariablesHash))
	{
		return;
	}

	ON_SCOPE_EXIT
	{
		UpToDateBagStruct = Value.GetPropertyBagStruct();
		UpToDateVariablesHash = VariablesHash;
	};

	// Build the descs that the bag should have. They depend only on the graph's variables (each variable gets a value desc followed by its
	// override toggle desc, in the graph's variable order), so every container for this graph builds the same descs and shares one bag
	// struct. Variables which share a GUID with an earlier variable are represented by that earlier variable's descs.
	TArray<FPropertyBagPropertyDesc> CanonicalDescs;
	CanonicalDescs.Reserve(GraphVariables.Num() * 2);
	TMap<FGuid, UMovieGraphVariable*> TrackedVariablesByGuid;
	TrackedVariablesByGuid.Reserve(GraphVariables.Num());
	for (UMovieGraphVariable* Variable : GraphVariables)
	{
		if (TrackedVariablesByGuid.Contains(Variable->GetGuid()))
		{
			continue;
		}

		FPropertyBagPropertyDesc ValueDesc;
		FPropertyBagPropertyDesc OverrideToggleDesc;
		if (GenerateVariableOverride(Variable, &ValueDesc, &OverrideToggleDesc))
		{
			TrackedVariablesByGuid.Add(Variable->GetGuid(), Variable);
			CanonicalDescs.Add(MoveTemp(ValueDesc));
			CanonicalDescs.Add(MoveTemp(OverrideToggleDesc));
		}
	}

	// A container with nothing to track doesn't need a bag
	if (!PropertyBag && CanonicalDescs.IsEmpty())
	{
		return;
	}

	const UPropertyBag* CanonicalBagStruct = UPropertyBag::GetOrCreateFromDescs(CanonicalDescs);
	if (PropertyBag == CanonicalBagStruct)
	{
		return;
	}

	TSet<FGuid> VariablesWithExistingAssignment;
	if (PropertyBag)
	{
		// The existing values are carried over to the new bag by desc ID. Containers saved before the IDs were derived from the variable
		// GUIDs have random IDs, so first move the values into a bag whose descs carry the IDs the new bag will use for the same variables.
		// Matching by ID (rather than by name) keeps values for variables that were renamed or retyped since the container was last updated.
		TArray<FPropertyBagPropertyDesc> RemappedDescs(PropertyBag->GetPropertyDescs());
		TSet<FGuid> RemappedIds;
		RemappedIds.Reserve(RemappedDescs.Num());
		bool bHasRemappedId = false;
		for (FPropertyBagPropertyDesc& Desc : RemappedDescs)
		{
			const FGuid VariableGuid = GetVariableGuidFromDesc(Desc);
			if (!TrackedVariablesByGuid.Contains(VariableGuid))
			{
				continue;
			}

			const bool bIsOverrideToggle = IsOverrideToggleDesc(Desc);
			if (!bIsOverrideToggle)
			{
				VariablesWithExistingAssignment.Add(VariableGuid);
			}

			const FGuid CanonicalId = bIsOverrideToggle ? MakeOverrideToggleDescId(VariableGuid) : MakeValueDescId(VariableGuid);
			bool bIsAlreadyUsed = false;
			RemappedIds.Add(CanonicalId, &bIsAlreadyUsed);
			if ((Desc.ID != CanonicalId) && !bIsAlreadyUsed)
			{
				Desc.ID = CanonicalId;
				bHasRemappedId = true;
			}
		}

		if (bHasRemappedId)
		{
			FInstancedPropertyBag RemappedValue;
			RemappedValue.InitializeFromBagStruct(UPropertyBag::GetOrCreateFromDescs(RemappedDescs));
			RemappedValue.CopyMatchingValuesByName(Value);
			Value = MoveTemp(RemappedValue);
		}
	}

	// Stale overrides (with no corresponding tracked variable) are not part of the new descs, so the migration drops them
	Value.MigrateToNewBagStruct(CanonicalBagStruct);

	// New assignments start with the value of the associated graph variable
	for (const TPair<FGuid, UMovieGraphVariable*>& TrackedVariable : TrackedVariablesByGuid)
	{
		if (!VariablesWithExistingAssignment.Contains(TrackedVariable.Key))
		{
			// Not ideal that this is being set by string, but it's the most universal method of setting all variable types and we don't need
			// to special-case for each variable type
			UMovieGraphVariable* GraphVariable = TrackedVariable.Value;
			Value.SetValueSerializedString(FName(GraphVariable->GetMemberName()), GraphVariable->GetValueSerializedString());
		}
	}
}
#endif

bool UMovieJobVariableAssignmentContainer::AddVariableAssignment(const UMovieGraphVariable* InGraphVariable)
{
	return InGraphVariable && FindOrGenerateVariableOverride(InGraphVariable);
}

bool UMovieJobVariableAssignmentContainer::SetVariableAssignmentEnableState(const UMovieGraphVariable* InGraphVariable, bool bIsEnabled)
{
	FPropertyBagPropertyDesc PropDesc;
	FPropertyBagPropertyDesc EditConditionPropDesc;
	const bool bAddIfNotExists = false;
	if (FindOrGenerateVariableOverride(InGraphVariable, &PropDesc, &EditConditionPropDesc, bAddIfNotExists))
	{
		const EPropertyBagResult Result = Value.SetValueBool(EditConditionPropDesc.Name, bIsEnabled);
		
		return Result == EPropertyBagResult::Success;
	}

	return false;
}

bool UMovieJobVariableAssignmentContainer::GetVariableAssignmentEnableState(const UMovieGraphVariable* InGraphVariable, bool& bOutIsEnabled)
{
	FPropertyBagPropertyDesc* PropDesc = nullptr;
	FPropertyBagPropertyDesc EditConditionPropDesc;
	const bool bAddIfNotExists = false;
	if (FindOrGenerateVariableOverride(InGraphVariable, PropDesc, &EditConditionPropDesc, bAddIfNotExists))
	{
		TValueOrError<bool, EPropertyBagResult> Result = Value.GetValueBool(EditConditionPropDesc.Name);
		if (Result.HasValue())
		{
			bOutIsEnabled = Result.GetValue();
		}
		
		return Result.HasValue();
	}

	return false;
}

FName UMovieJobVariableAssignmentContainer::ConvertVariableToInternalName(const UMovieGraphVariable* InGraphVariable) const
{
	FPropertyBagPropertyDesc PropDesc;
	FPropertyBagPropertyDesc EditConditionPropDesc;
	const bool bAddIfNotExists = false;

	// FindOrGenerateVariableOverride is non-const (because of the bAddIfNotExists option), but since we never add,
	// we're going to const-cast it so that we can call it from here.
	UMovieJobVariableAssignmentContainer* NonConstThis = const_cast<UMovieJobVariableAssignmentContainer*>(this);
	if (NonConstThis->FindOrGenerateVariableOverride(InGraphVariable, &PropDesc, &EditConditionPropDesc, bAddIfNotExists))
	{
		return PropDesc.Name;
	}

	return NAME_None;
}
