// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MovieJobVariableAssignmentContainer.h"

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Graph/MovieGraphCommon.h"
#include "Graph/MovieGraphConfig.h"
#include "Graph/MovieGraphUtils.h"
#include "Hash/xxhash.h"
#include "Misc/ITransaction.h"
#include "Misc/ScopeExit.h"
#include "MoviePipelineQueue.h"
#include "MovieRenderPipelineCoreModule.h"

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

	/** Returns true if InAssignments has an enabled override of InVariable, stored with the variable's current type. */
	bool HasEnabledOverrideOfCurrentType(UMovieJobVariableAssignmentContainer* InAssignments, const UMovieGraphVariable* InVariable)
	{
		bool bIsEnabled = false;
		return InAssignments && InVariable
			&& InAssignments->GetVariableAssignmentEnableState(InVariable, bIsEnabled) && bIsEnabled
			&& (InAssignments->GetValueType(InVariable) == InVariable->GetValueType())
			&& (InAssignments->GetValueTypeObject(InVariable) == InVariable->GetValueTypeObject())
			&& (InAssignments->GetValueContainerType(InVariable) == InVariable->GetValueContainerType());
	}

	/**
	 * Returns true if InVariable is a variable of InGraph (or if InGraph isn't loaded, so it can't be told). Assignments are looked up by
	 * variable name, so a variable of another graph that has the same name would otherwise be taken for this graph's variable.
	 */
	bool IsVariableOfGraph(const UMovieGraphVariable* InVariable, const UMovieGraphConfig* InGraph)
	{
		return !InGraph || (InVariable && (InVariable->GetOwningGraph() == InGraph));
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

	// Variables whose type changed since the container was last updated are collected, since their stored values generally can't be
	// migrated to the new type
	TArray<UMovieGraphVariable*> RetypedVariables;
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
			const FGuid VariableGuid = GetVariableGuidFromPropertyDesc(Desc);
			if (!TrackedVariablesByGuid.Contains(VariableGuid))
			{
				continue;
			}

			const bool bIsOverrideToggle = IsOverrideToggleDesc(Desc);
			if (!bIsOverrideToggle)
			{
				VariablesWithExistingAssignment.Add(VariableGuid);

				UMovieGraphVariable* Variable = TrackedVariablesByGuid.FindChecked(VariableGuid);
				if ((Desc.ValueType != static_cast<EPropertyBagPropertyType>(Variable->GetValueType()))
					|| (Desc.ValueTypeObject != Variable->GetValueTypeObject())
					|| (Desc.ContainerTypes.GetFirstContainerType() != static_cast<EPropertyBagContainerType>(Variable->GetValueContainerType())))
				{
					RetypedVariables.AddUnique(Variable);
				}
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
			const FName VariableName(GraphVariable->GetMemberName());
			Value.SetValueSerializedString(VariableName, GraphVariable->GetValueSerializedString());

			// Record the value as the one last synced, so the assignment counts as not changed by the user (see SyncNonOverriddenValues())
			const TValueOrError<FString, EPropertyBagResult> SeededValue = Value.GetValueSerializedString(VariableName);
			if (SeededValue.HasValue())
			{
				LastSyncedInheritedValues.Add(GraphVariable->GetGuid(), SeededValue.GetValue());
			}
		}
	}

	// A value that was migrated to a new type is generally meaningless (often the type's zero value), so don't keep using it as an
	// override; start over from the variable's default instead.
	for (UMovieGraphVariable* RetypedVariable : RetypedVariables)
	{
		bool bWasOverrideEnabled = false;
		GetVariableAssignmentEnableState(RetypedVariable, bWasOverrideEnabled);

		const FName VariableName = ConvertVariableToInternalName(RetypedVariable);
		Value.SetValueSerializedString(VariableName, RetypedVariable->GetValueSerializedString());
		SetVariableAssignmentEnableState(RetypedVariable, false);

		const TValueOrError<FString, EPropertyBagResult> ResetValue = Value.GetValueSerializedString(VariableName);
		if (ResetValue.HasValue())
		{
			LastSyncedInheritedValues.Add(RetypedVariable->GetGuid(), ResetValue.GetValue());
		}

		if (bWasOverrideEnabled)
		{
			UE_LOGF(LogMovieRenderPipeline, Warning, "The override of variable '%ls' (graph '%ls') on '%ls' was disabled because the variable's type changed. Its value was reset to the variable's default.",
				*RetypedVariable->GetMemberName(), *LoadedPreset->GetName(), *GetPathNameSafe(GetOuter()));
		}
	}
}

void UMovieJobVariableAssignmentContainer::SyncNonOverriddenValues()
{
	const UPropertyBag* PropertyBag = Value.GetPropertyBagStruct();
	if (!PropertyBag || !GraphPreset.Get())
	{
		return;
	}

	// Within a transaction (eg, one that changes a job's override which a shot inherits), undo has to restore the synced values and their
	// records along with the change that led to them, so this is called before each change. Assignments are also synced outside of
	// transactions (eg, when the job details are displayed), where Modify() would mark the queue as dirty.
	bool bIsRecordedForUndo = false;
	auto RecordForUndo = [this, &bIsRecordedForUndo]()
	{
		if (GUndo && !bIsRecordedForUndo)
		{
			Modify();
			bIsRecordedForUndo = true;
		}
	};

	TSet<FGuid> TrackedVariableGuids;
	for (const FPropertyBagPropertyDesc& Desc : PropertyBag->GetPropertyDescs())
	{
		if (UE::MovieGraph::Private::VariableAssignmentContainer::IsOverrideToggleDesc(Desc))
		{
			continue;
		}

		const UMovieGraphVariable* Variable = FindGraphVariableByPropertyName(Desc.Name);
		if (!Variable)
		{
			continue;
		}

		const FGuid& VariableGuid = Variable->GetGuid();
		TrackedVariableGuids.Add(VariableGuid);

		bool bIsOverrideEnabled = false;
		if (!GetVariableAssignmentEnableState(Variable, bIsOverrideEnabled))
		{
			continue;
		}

		if (bIsOverrideEnabled)
		{
			// An enabled override is never changed. If it has no record (eg, a container saved before records were kept), it gets one, so
			// that a value that differs from the inherited value counts as changed by the user (and is kept) if the override is disabled later.
			if (!LastSyncedInheritedValues.Contains(VariableGuid))
			{
				RecordForUndo();
				LastSyncedInheritedValues.Add(VariableGuid, GetInheritedValueSerializedString(Variable));
			}

			continue;
		}

		const TValueOrError<FString, EPropertyBagResult> CurrentValue = Value.GetValueSerializedString(Desc.Name);
		if (!CurrentValue.HasValue())
		{
			continue;
		}

		// Without a record (eg, a container saved before records were kept), the value can't be told apart from a customized one, so it's
		// synced once.
		const FString InheritedValue = GetInheritedValueSerializedString(Variable);
		const FString* LastSyncedValue = LastSyncedInheritedValues.Find(VariableGuid);
		const bool bIsCustomized = LastSyncedValue && (*LastSyncedValue != CurrentValue.GetValue()) && (InheritedValue != CurrentValue.GetValue());
		if (bIsCustomized)
		{
			continue;
		}

		if (InheritedValue != CurrentValue.GetValue())
		{
			RecordForUndo();
			Value.SetValueSerializedString(Desc.Name, InheritedValue);
		}

		const TValueOrError<FString, EPropertyBagResult> SyncedValue = Value.GetValueSerializedString(Desc.Name);
		const FString& NewLastSyncedValue = SyncedValue.HasValue() ? SyncedValue.GetValue() : InheritedValue;
		if (!LastSyncedValue || (*LastSyncedValue != NewLastSyncedValue))
		{
			RecordForUndo();
			LastSyncedInheritedValues.Add(VariableGuid, NewLastSyncedValue);
		}
	}

	for (TMap<FGuid, FString>::TIterator It = LastSyncedInheritedValues.CreateIterator(); It; ++It)
	{
		if (!TrackedVariableGuids.Contains(It.Key()))
		{
			RecordForUndo();
			It.RemoveCurrent();
		}
	}
}

bool UMovieJobVariableAssignmentContainer::HasEnabledVariableAssignment(const bool bExcludeJobOnlyVariables, TArray<FString>* OutVariableNames) const
{
	using namespace UE::MovieGraph::Private::VariableAssignmentContainer;

	const UPropertyBag* PropertyBag = Value.GetPropertyBagStruct();
	if (!PropertyBag)
	{
		return false;
	}

	// This runs every frame for each row of the queue editor, so the override toggles are read directly rather than looked up per variable
	const UMovieGraphConfig* Graph = GraphPreset.Get();
	const TArray<UMovieGraphVariable*> GraphVariables = Graph ? Graph->GetVariables() : TArray<UMovieGraphVariable*>();

	bool bHasEnabledAssignment = false;
	for (const FPropertyBagPropertyDesc& Desc : PropertyBag->GetPropertyDescs())
	{
		if (!IsOverrideToggleDesc(Desc))
		{
			continue;
		}

		const TValueOrError<bool, EPropertyBagResult> IsEnabledResult = Value.GetValueBool(Desc.Name);
		if (!IsEnabledResult.HasValue() || !IsEnabledResult.GetValue())
		{
			continue;
		}

		// Evaluation ignores overrides of variables that were deleted or are no longer exposed (until the assignments are updated and the
		// overrides removed), so they don't count either
		const UMovieGraphVariable* Variable = nullptr;
		if (Graph)
		{
			const FGuid VariableGuid = GetVariableGuidFromPropertyDesc(Desc);
			UMovieGraphVariable* const* FoundVariable = GraphVariables.FindByPredicate([&VariableGuid](const UMovieGraphVariable* InVariable)
			{
				return InVariable && (InVariable->GetGuid() == VariableGuid);
			});

			Variable = FoundVariable ? *FoundVariable : nullptr;
			if (!Variable || !Variable->IsExposedAsOverride() || (bExcludeJobOnlyVariables && Variable->IsRestrictedToJob()))
			{
				continue;
			}
		}

		bHasEnabledAssignment = true;
		if (!OutVariableNames)
		{
			return true;
		}

		if (Variable)
		{
			OutVariableNames->AddUnique(Variable->GetMemberName());
		}
	}

	return bHasEnabledAssignment;
}
#endif

#if WITH_EDITORONLY_DATA
FGuid UMovieJobVariableAssignmentContainer::GetVariableGuidFromPropertyDesc(const FPropertyBagPropertyDesc& InPropertyDesc)
{
	const FPropertyBagPropertyDescMetaData* Meta = InPropertyDesc.MetaData.FindByPredicate([](const FPropertyBagPropertyDescMetaData& MetaData)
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
}
#endif

#if WITH_EDITOR
const UMovieGraphVariable* UMovieJobVariableAssignmentContainer::FindGraphVariableByPropertyName(const FName InPropertyName) const
{
	const UMovieGraphConfig* Graph = GraphPreset.Get();
	const FPropertyBagPropertyDesc* Desc = Value.FindPropertyDescByName(InPropertyName);
	// No check for override toggle descs is needed (and checking for their name prefix would reject variables given a name that starts
	// with it): a toggle's name is the prefix followed by its desc ID, so no graph variable's name and GUID both match it below.
	if (!Graph || !Desc)
	{
		return nullptr;
	}

	const FGuid VariableGuid = GetVariableGuidFromPropertyDesc(*Desc);

	// The variable is looked up by name elsewhere (see ConvertVariableToInternalName()), so the name has to match too. When the GUID is
	// known, it also has to match, so a different variable that took the name before the assignments were updated isn't returned. The
	// GUID is checked first since it's cheap (this runs every frame for each row of the details panel), so only the variable with a
	// matching GUID gets its name converted.
	const TArray<UMovieGraphVariable*> GraphVariables = Graph->GetVariables();
	UMovieGraphVariable* const* FoundVariable = GraphVariables.FindByPredicate([Desc, &VariableGuid](const UMovieGraphVariable* Variable)
	{
		return Variable
			&& (!VariableGuid.IsValid() || (Variable->GetGuid() == VariableGuid))
			&& (FName(Variable->GetMemberName()) == Desc->Name);
	});

	return FoundVariable ? *FoundVariable : nullptr;
}
#endif

FString UMovieJobVariableAssignmentContainer::GetInheritedValueSerializedString(const UMovieGraphVariable* InGraphVariable) const
{
	if (!InGraphVariable)
	{
		UE::MovieGraph::ReportScriptError(FString::Printf(TEXT("%hs: A graph variable must be provided."), __FUNCTION__));
		return FString();
	}

	if (ConvertVariableToInternalName(InGraphVariable).IsNone()
		|| !UE::MovieGraph::Private::VariableAssignmentContainer::IsVariableOfGraph(InGraphVariable, GraphPreset.Get()))
	{
		UE::MovieGraph::ReportScriptError(FString::Printf(
			TEXT("%hs: There is no assignment for variable '%s' in this container."), __FUNCTION__, *InGraphVariable->GetMemberName()));
		return FString();
	}

	if (UMovieJobVariableAssignmentContainer* InheritedAssignments = FindInheritedAssignments(InGraphVariable))
	{
		return InheritedAssignments->GetValueSerializedString(InGraphVariable);
	}

	// GetValueSerializedString() doesn't modify the variable; it just isn't marked const
	return const_cast<UMovieGraphVariable*>(InGraphVariable)->GetValueSerializedString();
}

UMovieJobVariableAssignmentContainer* UMovieJobVariableAssignmentContainer::FindInheritedAssignments(const UMovieGraphVariable* InGraphVariable) const
{
	if (!InGraphVariable)
	{
		return nullptr;
	}

	// During evaluation, a shot's variable takes the first enabled override from the shot's assignments for its own graph, then the shot's
	// override of the primary graph, then the job's assignments (see UMovieGraphVariableNode::ContextHasEnabledAssignmentForVariable()).
	// A disabled override inherits from the containers after it in that order; mirror that here. Job (and other) assignments are last, so
	// they inherit the graph variable's default.
	const UMovieGraphConfig* Graph = GraphPreset.Get();
	const UMoviePipelineExecutorShot* Shot = GetTypedOuter<UMoviePipelineExecutorShot>();
	const UMoviePipelineExecutorJob* Job = Shot ? Shot->GetTypedOuter<UMoviePipelineExecutorJob>() : nullptr;
	if (!Graph || !Job)
	{
		return nullptr;
	}

	constexpr bool bIsForPrimaryOverrides = true;
	UMovieJobVariableAssignmentContainer* ShotPrimaryAssignments = Shot->FindJobVariableAssignmentsForGraph(Graph, bIsForPrimaryOverrides);
	const bool bIsShotOwnAssignments = (Shot->FindJobVariableAssignmentsForGraph(Graph) == this);
	if (!bIsShotOwnAssignments && (ShotPrimaryAssignments != this))
	{
		return nullptr;
	}

	using UE::MovieGraph::Private::VariableAssignmentContainer::HasEnabledOverrideOfCurrentType;

	// Evaluation skips the shot's override of the primary graph for variables restricted to the job level
	if (bIsShotOwnAssignments && !InGraphVariable->IsRestrictedToJob() && HasEnabledOverrideOfCurrentType(ShotPrimaryAssignments, InGraphVariable))
	{
		return ShotPrimaryAssignments;
	}

	UMovieJobVariableAssignmentContainer* JobAssignments = Job->FindJobVariableAssignmentsForGraph(Graph);
	return HasEnabledOverrideOfCurrentType(JobAssignments, InGraphVariable) ? JobAssignments : nullptr;
}

#if WITH_EDITOR
UMovieJobVariableAssignmentContainer* UMovieJobVariableAssignmentContainer::FindOverridingAssignments(const UMovieGraphVariable* InGraphVariable) const
{
	if (!InGraphVariable)
	{
		return nullptr;
	}

	// Only a shot's override of the primary graph can be overridden: by the shot's assignments for its own graph, which evaluation checks
	// first (see UMovieGraphVariableNode::ContextHasEnabledAssignmentForVariable())
	UMovieGraphConfig* Graph = GraphPreset.Get();
	const UMoviePipelineExecutorShot* Shot = GetTypedOuter<UMoviePipelineExecutorShot>();
	constexpr bool bIsForPrimaryOverrides = true;
	if (!Graph || !Shot || (Shot->FindJobVariableAssignmentsForGraph(Graph, bIsForPrimaryOverrides) != this))
	{
		return nullptr;
	}

	// The details panel calls this every frame for each row, so the cheap check comes first: usually the shot's own assignments don't have an
	// enabled override of the variable (or don't exist), and the shot's graph hierarchy doesn't need to be walked
	UMovieJobVariableAssignmentContainer* ShotOwnAssignments = Shot->FindJobVariableAssignmentsForGraph(Graph);
	if (!UE::MovieGraph::Private::VariableAssignmentContainer::HasEnabledOverrideOfCurrentType(ShotOwnAssignments, InGraphVariable))
	{
		return nullptr;
	}

	// Like evaluation, only consult the shot's own assignments if the graph is part of the shot's own graph (or its subgraphs); there may be
	// a stale container for another graph until the assignments are updated
	UMovieGraphConfig* ShotGraph = Shot->GetGraphPreset();
	if (!ShotGraph)
	{
		return nullptr;
	}

	TSet<UMovieGraphConfig*> ShotGraphHierarchy = { ShotGraph };
	ShotGraph->GetAllContainedSubgraphs(ShotGraphHierarchy);
	return ShotGraphHierarchy.Contains(Graph) ? ShotOwnAssignments : nullptr;
}

UMovieJobVariableAssignmentContainer* UMovieJobVariableAssignmentContainer::FindAssignmentsUsedForEvaluation(const UMovieGraphVariable* InGraphVariable)
{
	if (UMovieJobVariableAssignmentContainer* OverridingAssignments = FindOverridingAssignments(InGraphVariable))
	{
		return OverridingAssignments;
	}

	if (UE::MovieGraph::Private::VariableAssignmentContainer::HasEnabledOverrideOfCurrentType(this, InGraphVariable))
	{
		return this;
	}

	return FindInheritedAssignments(InGraphVariable);
}
#endif

bool UMovieJobVariableAssignmentContainer::ResetValueToInherited(const UMovieGraphVariable* InGraphVariable)
{
	if (!InGraphVariable)
	{
		UE::MovieGraph::ReportScriptError(FString::Printf(TEXT("%hs: A graph variable must be provided."), __FUNCTION__));
		return false;
	}

	const FName PropertyName = ConvertVariableToInternalName(InGraphVariable);
	if (PropertyName.IsNone() || !UE::MovieGraph::Private::VariableAssignmentContainer::IsVariableOfGraph(InGraphVariable, GraphPreset.Get()))
	{
		UE::MovieGraph::ReportScriptError(FString::Printf(
			TEXT("%hs: There is no assignment for variable '%s' in this container."), __FUNCTION__, *InGraphVariable->GetMemberName()));
		return false;
	}

	if (Value.SetValueSerializedString(PropertyName, GetInheritedValueSerializedString(InGraphVariable)) != EPropertyBagResult::Success)
	{
		return false;
	}

#if WITH_EDITORONLY_DATA
	// If the override is disabled later, the assignment then counts as not changed by the user and follows its inherited value
	const TValueOrError<FString, EPropertyBagResult> ResetValue = Value.GetValueSerializedString(PropertyName);
	if (ResetValue.HasValue())
	{
		LastSyncedInheritedValues.Add(InGraphVariable->GetGuid(), ResetValue.GetValue());
	}
#endif

	return true;
}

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
