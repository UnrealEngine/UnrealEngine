// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VariableReferencePropertyCustomization.h"

#include "PropertyHandle.h"
#include "DetailWidgetRow.h"
#include "EngineLogs.h"
#include "IPropertyUtilities.h"
#include "Variables/SVariablePickerCombo.h"
#include "UncookedOnlyUtils.h"
#include "RigVMCore/RigVMRegistry.h"
#include "Variables/AnimNextVariableReference.h"
#include "Variables/UAFInputVariableReference.h"
#include "Variables/UAFOutputVariableReference.h"
#include "Variables/VariablePickerArgs.h"
#include "AnimNextRigVMAsset.h"
#include "ScopedTransaction.h"
#include "Framework/Commands/UIAction.h"
#include "Styling/AppStyle.h"
#include "Textures/SlateIcon.h"
#include "Component/AnimNextComponent.h"
#include "Factory/SystemFactory.h"
#include "Module/UAFSystemAssetData.h"
#include "UAF/UAFAssetFactory.h"
#include "Variables/AnimNextSoftVariableReference.h"

#define LOCTEXT_NAMESPACE "VariableReferencePropertyCustomization"

namespace UE::UAF::Editor
{

void FVariableReferencePropertyCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> InPropertyHandle, FDetailWidgetRow& InHeaderRow, IPropertyTypeCustomizationUtils& InCustomizationUtils)
{
	PropertyHandle = InPropertyHandle;

	const FString& AllowedType = PropertyHandle->GetMetaData("AllowedType");
	if (!TryParseAllowedTypeMetadata(AllowedType, FilterType))
	{
		const FProperty* Property = PropertyHandle->GetProperty();
		UE_LOGF(LogAnimation, Warning, "AllowedType '%ls' on %ls names no known type. The variable picker shows all types.",
			*AllowedType, Property != nullptr ? *Property->GetPathName() : TEXT("None"));
	}
	const bool bRequireExactType = IsMetadataFlagSet(PropertyHandle->HasMetaData("AllowedTypeExact"), PropertyHandle->GetMetaData("AllowedTypeExact"));

	bIsContextSensitive = PropertyHandle->GetMetaData("ShowAll") != TEXT("true");

	// Prefer grabbing objects from the details view itself if possible, otherwise try falling back to the property handles outers
	TArray<TWeakObjectPtr<UObject>> Objects;
	if (const TSharedPtr<IPropertyUtilities> PropertyUtilities = InCustomizationUtils.GetPropertyUtilities())
	{
		Objects = PropertyUtilities->GetSelectedObjects();
	}
	else
	{
		TArray<UObject*> OuterObjects;
		PropertyHandle->GetOuterObjects(OuterObjects);
		Objects.Append(OuterObjects);
	}

	for (TWeakObjectPtr<UObject> WeakObject : Objects)
	{
		if (UObject* Object = WeakObject.Get())
		{
			UUAFRigVMAsset* Asset = Cast<UUAFRigVMAsset>(Object);
			if (Asset != nullptr)
			{
				FilterAssets.Add(Asset);
			}

			UUAFRigVMAsset* OuterAsset = Object->GetTypedOuter<UUAFRigVMAsset>();
			if (OuterAsset != nullptr)
			{
				FilterAssets.Add(OuterAsset);
			}
			
			UUAFComponent* Component = Cast<UUAFComponent>(Object);
			if (Component != nullptr)
			{
				const UUAFSystem* System = nullptr;
				
				if (Component->GetAssetData().IsValid())
				{
					if (Component->GetAssetData().GetScriptStruct()->IsChildOf<FUAFSystemFactoryAsset_System>())
					{
						System = Component->GetAssetData().Get<FUAFSystemFactoryAsset_System>().System.Get();
					}
					else
					{
						FUAFSystemFactoryParams FactoryParams = FSystemFactory::GetDefaultParamsForAsset(Component->GetAssetData());
						System = FSystemFactory::BuildSystem(FactoryParams.GetBuilder());
					}
				}
				
				if (System)
				{
					FilterAssets.Add(System);
				}
			}
		}
	}
	
	// Add any referenced assets
	TArray<TWeakObjectPtr<const UUAFRigVMAsset>> ReferencedAssets;
	for (TWeakObjectPtr<const UUAFRigVMAsset> FilterAsset : FilterAssets)
	{
		for (const UUAFRigVMAsset* ReferencedAsset : FilterAsset->GetReferencedVariableAssets())
		{
			ReferencedAssets.Add(ReferencedAsset);
		}
	}
	
	FilterAssets.Append(ReferencedAssets);

	FVariablePickerArgs Args;
	Args.OnVariablePicked = FOnVariablePicked::CreateLambda([this](const FAnimNextSoftVariableReference& InVariableReference, const FAnimNextParamType& InType)
	{
		SetVariableReference(InVariableReference, LOCTEXT("PickVariableReference", "Pick Variable Reference"));
	});
	Args.OnVariableCleared = FSimpleDelegate::CreateSP(this, &FVariableReferencePropertyCustomization::ClearVariableReference);

	PropertyHandle->SetOnPropertyValueChanged(FSimpleDelegate::CreateSP(this, &FVariableReferencePropertyCustomization::RefreshValue));
	PropertyHandle->SetOnChildPropertyValueChanged(FSimpleDelegate::CreateSP(this, &FVariableReferencePropertyCustomization::RefreshValue));

	if (FilterType.IsValid())
	{
		Args.CompatibleTypes = { FilterType };
		Args.bRequireExactType = bRequireExactType;
	}

	Args.OnFilterVariableType = FOnFilterVariableType::CreateLambda([](const FAnimNextParamType& InParamType) -> EFilterVariableResult
	{
		if (InParamType.IsValid())
		{
			const FRigVMTemplateArgumentType RigVMType = InParamType.ToRigVMTemplateArgument();
			if (!RigVMType.IsValid() || FRigVMRegistry::Get().GetTypeIndex(RigVMType) == INDEX_NONE)
			{
				return EFilterVariableResult::Exclude;
			}
		}
		return EFilterVariableResult::Include;
	});

	const FStructProperty* StructProperty = CastField<FStructProperty>(PropertyHandle->GetProperty());
	const bool bInputVariablesOnly = StructProperty != nullptr && StructProperty->Struct->IsChildOf(FUAFInputVariableReference::StaticStruct());
	Args.SetExcludedScopesFromMetadata(PropertyHandle->GetMetaData("ExcludeScope"), bInputVariablesOnly);

	const bool bOutputVariablesOnly = StructProperty != nullptr && StructProperty->Struct->IsChildOf(FUAFOutputVariableReference::StaticStruct());

	if (bInputVariablesOnly || bOutputVariablesOnly)
	{
		Args.OnGetIncludeExcludeFilter = FOnGetIncludeExcludeFilter::CreateLambda([bOutputVariablesOnly](EAnimNextExportedVariableFlags& OutFlagInclusionFilter, EAnimNextExportedVariableFlags& OutFlagExclusionFilter)
		{
			OutFlagInclusionFilter = EAnimNextExportedVariableFlags::Declared
				| (bOutputVariablesOnly ? EAnimNextExportedVariableFlags::Output : EAnimNextExportedVariableFlags::Input);
			OutFlagExclusionFilter = EAnimNextExportedVariableFlags::Referenced;
		});
	}
	else if (FilterAssets.Num() > 0)
	{
		Args.OnIsContextSensitive = FOnIsContextSensitive::CreateLambda([this]()
		{
			return bIsContextSensitive;
		});
		Args.OnContextSensitivityChanged = FOnContextSensitivityChanged::CreateLambda([this](bool bInIsContextSensitive)
		{
			bIsContextSensitive = bInIsContextSensitive;
		});

		Args.OnGetIncludeExcludeFilter = FOnGetIncludeExcludeFilter::CreateLambda([this](EAnimNextExportedVariableFlags& OutFlagInclusionFilter, EAnimNextExportedVariableFlags& OutFlagExclusionFilter)
		{
			// If we are context-sensitive and we have filter assets, we allow private variable references from those assets
			if (bIsContextSensitive && FilterAssets.Num() > 0)
			{
				OutFlagInclusionFilter = EAnimNextExportedVariableFlags::Declared;
				OutFlagExclusionFilter = EAnimNextExportedVariableFlags::Referenced;
			}
			else
			{
				OutFlagInclusionFilter = EAnimNextExportedVariableFlags::Declared | EAnimNextExportedVariableFlags::Public;
				OutFlagExclusionFilter = EAnimNextExportedVariableFlags::Referenced;
			}
		});
	}

	Args.OnFilterVariable = FOnFilterVariable::CreateLambda([this](const FAnimNextSoftVariableReference& InVariableReference)
	{
		if (FilterAssets.Num() == 0 || !bIsContextSensitive)
		{
			return EFilterVariableResult::Include;
		}

		return IsVariableOwnedByAssets(InVariableReference, FilterAssets) ? EFilterVariableResult::Include : EFilterVariableResult::Exclude;
	});

	TSharedPtr<SVariablePickerCombo> Combo;

	InHeaderRow
	.AddCustomContextMenuAction(
		FUIAction(
			FExecuteAction::CreateSP(this, &FVariableReferencePropertyCustomization::ClearVariableReference),
			FCanExecuteAction::CreateSP(this, &FVariableReferencePropertyCustomization::CanClearVariableReference)),
		LOCTEXT("ClearVariableReference", "Clear"),
		LOCTEXT("ClearVariableReferenceTooltip", "Clear the variable reference"),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "GenericCommands.Delete"))
	.NameContent()
	[
		PropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	[
		SAssignNew(Combo, SVariablePickerCombo)
		.PickerArgs(Args)
		.VariableName_Lambda([this]()
		{
			return bMultipleValues ? LOCTEXT("MultipleValues", "Multiple Values") : FText::FromName(CachedVariableReference.GetName());
		})
		.VariableTooltip_Lambda([this]()
		{
			return bMultipleValues ? LOCTEXT("MultipleValues", "Multiple Values") : FText::Format(LOCTEXT("VariableTooltipFormat", "{0}\n{1}"), FText::FromName(CachedVariableReference.GetName()), FText::FromString(CachedVariableReference.GetSoftObjectPath().ToString()));
		})
		.OnGetVariableReference_Lambda([this]()
		{
			return CachedVariableReference;
		})
		.OnGetVariableType_Lambda([this]()
		{
			return CachedType;
		})
	];

	PickerCombo = Combo;

	UpdateCachedData();
}

void FVariableReferencePropertyCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> InPropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
}

void FVariableReferencePropertyCustomization::PostUndo(bool bSuccess)
{
	RefreshValue();
}

void FVariableReferencePropertyCustomization::PostRedo(bool bSuccess)
{
	RefreshValue();
}

void FVariableReferencePropertyCustomization::RefreshValue()
{
	if (!PropertyHandle.IsValid() || !PropertyHandle->IsValidHandle())
	{
		return;
	}

	UpdateCachedData();

	if (const TSharedPtr<SVariablePickerCombo> Combo = PickerCombo.Pin())
	{
		Combo->RequestRefresh();
	}
}

void FVariableReferencePropertyCustomization::SetVariableReference(const FAnimNextSoftVariableReference& InVariableReference, const FText& InTransactionText)
{
	FScopedTransaction Transaction(InTransactionText);

	PropertyHandle->NotifyPreChange();

	PropertyHandle->EnumerateRawData([this, &InVariableReference](void* RawData, const int32 DataIndex, const int32 NumDatas)
	{
		SetValue(InVariableReference, RawData);
		return true;
	});

	PropertyHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
	PropertyHandle->NotifyFinishedChangingProperties();

	RefreshValue();
}

void FVariableReferencePropertyCustomization::ClearVariableReference()
{
	SetVariableReference(FAnimNextSoftVariableReference(), LOCTEXT("ClearVariableReferenceTransaction", "Clear Variable Reference"));
}

bool FVariableReferencePropertyCustomization::CanClearVariableReference() const
{
	return PropertyHandle.IsValid() && PropertyHandle->IsEditable() && (bMultipleValues || !CachedVariableReference.IsNone());
}

void FVariableReferencePropertyCustomization::SetValue(const FAnimNextSoftVariableReference& InVariableReference, void* InValue) const
{
	FAnimNextVariableReference& VariableReference = *static_cast<FAnimNextVariableReference*>(InValue);
	VariableReference = FAnimNextVariableReference(InVariableReference);
}

FAnimNextSoftVariableReference FVariableReferencePropertyCustomization::GetValue(const void* InValue) const
{
	return FAnimNextSoftVariableReference(*static_cast<const FAnimNextVariableReference*>(InValue));
}

void FVariableReferencePropertyCustomization::UpdateCachedData()
{
	bMultipleValues = false;
	CachedVariableReference = FAnimNextSoftVariableReference();
	CachedType = FAnimNextParamType();

	TOptional<FAnimNextParamType> CommonType;
	TOptional<FAnimNextSoftVariableReference> CommonVariableReference;
	PropertyHandle->EnumerateConstRawData([this, &CommonType, &CommonVariableReference](const void* RawData, const int32 DataIndex, const int32 NumDatas)
	{
		if (RawData == nullptr)
		{
			CommonVariableReference = FAnimNextSoftVariableReference();
			CommonType = FAnimNextParamType();
			return true;
		}
		
		FAnimNextSoftVariableReference VariableReference = GetValue(RawData);
		if(!CommonVariableReference.IsSet())
		{
			CommonVariableReference = FAnimNextSoftVariableReference(VariableReference);
		}
		else if(CommonVariableReference.GetValue() != VariableReference)
		{
			// No common variable reference
			CommonVariableReference = FAnimNextSoftVariableReference();
		}

		FAnimNextParamType Type = UncookedOnly::FUtils::FindVariableType(VariableReference);
		if(!CommonType.IsSet())
		{
			CommonType = Type;
		}
		else if(CommonType.GetValue() != Type)
		{
			// No common type
			CommonType = FAnimNextParamType();
		}
		return true;
	});

	if (CommonVariableReference.IsSet())
	{
		CachedVariableReference = CommonVariableReference.GetValue();
	}
	else
	{
		bMultipleValues = true;
	}

	if (CommonType.IsSet())
	{
		CachedType = CommonType.GetValue();
	}
}

}

#undef LOCTEXT_NAMESPACE
