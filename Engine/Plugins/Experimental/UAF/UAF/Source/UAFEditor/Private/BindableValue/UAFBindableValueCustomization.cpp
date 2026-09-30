// Copyright Epic Games, Inc. All Rights Reserved.

#include "BindableValue/UAFBindableValueCustomization.h"

#include "DetailWidgetRow.h"
#include "HAL/IConsoleManager.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/UIAction.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Textures/SlateIcon.h"
#include "StructUtils/PropertyBag.h"
#include "UObject/UnrealType.h"
#include "UObject/StructOnScope.h"
#include "IPropertyUtilities.h"

#include "AnimNextFunctionReference.h"
#include "AnimNextRigVMAsset.h"
#include "AnimNextRigVMAssetEditorData.h"
#include "Common/SRigVMFunctionPicker.h"
#include "Variables/SVariablePicker.h"
#include "UncookedOnlyUtils.h"
#include "Variables/VariablePickerArgs.h"
#include "Variables/AnimNextVariableReference.h"
#include "Variables/AnimNextSoftVariableReference.h"
#include "Param/ParamType.h"

#include "BindableValue/UAFBindableTypes.h"
#include "BindableValue/UAFPropertyBinding.h"
#include "BindableValue/SBindableValueDropTarget.h"
#include "PropertyBindingPath.h"
#include "BindingPropertyUtils.h"
#include "Settings/UAFEditorProjectSettings.h"
#include "Settings/UAFEditorUserSettings.h"
#include "SEnumCombo.h"
#include "IDetailChildrenBuilder.h"
#include "DetailLayoutBuilder.h"
#include "InstancedStructDetails.h"
#include "PropertyBagDetails.h"
#include "Widgets/Images/SImage.h"
#include "Styling/StyleColors.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSegmentedControl.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "PropertyCustomizationHelpers.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Param/ParamCompatibility.h"
#include "Param/ParamUtils.h"
#include "RigVMCore/RigVMGraphFunctionDefinition.h"
#include "RigVMModel/RigVMClient.h"
#include "RigVMModel/RigVMNotifications.h"
#include "RigVMModel/RigVMFunctionLibrary.h"
#include "RigVMModel/Nodes/RigVMLibraryNode.h"
#include "EditorUtils.h"
#include "UAFStyle.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Modules/ModuleManager.h"
#include "IWorkspaceEditor.h"
#include "IWorkspaceEditorModule.h"
#include "Workspace/AnimNextWorkspaceFactory.h"

#include "Widgets/Input/SComboButton.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetRegistry/AssetData.h"
#include "Fonts/FontMeasure.h"

#define LOCTEXT_NAMESPACE "UAFBindableValueCustomization"

DEFINE_LOG_CATEGORY_STATIC(LogUAFBindableValue, Log, All);

namespace
{

// Below this the picker is arranged narrower than its own chrome and the dropdown caret lands on the type lozenge.
constexpr float BindingPickerMinWidth = 72.f;

/**
 * Resolves the allowed element type from a meta tag on InPropertyHandle. For an array element the
 * lookup transparently reads the tag from the parent array property. Returns null (and warns) if
 * the tag is present but unresolvable. T is UScriptStruct or UClass.
 */
template<typename T>
T* ResolveTypeFromMetaTag(TSharedPtr<IPropertyHandle> InPropertyHandle, const FName MetaKey)
{
	if (!InPropertyHandle.IsValid() || !InPropertyHandle->HasMetaData(MetaKey))
	{
		return nullptr;
	}

	const FString& TypePath = InPropertyHandle->GetMetaData(MetaKey);
	if (TypePath.IsEmpty())
	{
		return nullptr;
	}

	T* ResolvedType = UClass::TryFindTypeSlow<T>(TypePath);
	if (ResolvedType == nullptr)
	{
		ResolvedType = LoadObject<T>(nullptr, *TypePath);
	}

	UE_CLOGF(ResolvedType == nullptr, LogUAFBindableValue, Warning,
		"Bindable element-type meta tag '%ls=\"%ls\" could not be resolved; element will be unrestricted.",
		*MetaKey.ToString(), *TypePath);

	return ResolvedType;
}

/** Value rows of a FBindableContainer's constant bag: fixed layout (the node declares the type), disabled while bound. */
class FBindableContainerValueDetails : public FPropertyBagInstanceDataDetails
{
public:
	FBindableContainerValueDetails(const FConstructParams& InParams, TAttribute<bool> bInIsEnabled)
		: FPropertyBagInstanceDataDetails(InParams)
		, bIsEnabled(MoveTemp(bInIsEnabled))
	{
	}

	virtual void OnChildRowAdded(IDetailPropertyRow& ChildRow) override
	{
		FPropertyBagInstanceDataDetails::OnChildRowAdded(ChildRow);
		ChildRow.IsEnabled(bIsEnabled);
	}

private:
	TAttribute<bool> bIsEnabled;
};

} // anonymous namespace

namespace UE::UAF::Editor
{

const FName FBindableValueCustomization::BindableStructTypeMetaKey(TEXT("BindableStructType"));
const FName FBindableValueCustomization::BindableObjectTypeMetaKey(TEXT("BindableObjectType"));

bool FBindableValueCustomization::ShouldApplyPickerTypeFilter(const UScriptStruct* BindableStruct, bool bRequireBinding)
{
	if (BindableStruct == nullptr)
	{
		return true;
	}

	if (!bRequireBinding)
	{
		return true;
	}

	// For polymorphic bindables with RequireBinding, the type discriminator
	// (EnumClass / StructClass / ObjectClass) is set from the picked variable.
	// Filtering the picker by it would lock the user into the first-picked type.
	// FBindableContainer is not among them: its type is declared by the node, so filtering applies.
	return BindableStruct != FBindableEnum::StaticStruct()
		&& BindableStruct != FBindableStruct::StaticStruct()
		&& BindableStruct != FBindableObject::StaticStruct();
}


FBindableValueCustomization::FBindableValueCustomization(TWeakPtr<UE::Workspace::IWorkspaceEditor> InWorkspaceEditor) 
	: WeakWorkspaceEditor(MoveTemp(InWorkspaceEditor))
{
}

FBindableValueCustomization::~FBindableValueCustomization()
{
	if (OnAssetUpdatedHandle.IsValid())
	{
		if (IAssetRegistry* AssetRegistry = IAssetRegistry::Get())
		{
			AssetRegistry->OnAssetUpdated().Remove(OnAssetUpdatedHandle);
		}
	}
}

FText FBindableValueCustomization::BuildBindingTooltip(const FUAFPropertyBinding& InBinding) const
{
	TStringBuilder<256> Builder;
	if (InBinding.SourceType == EUAFBindingSourceType::Function && !InBinding.SourceFunction.IsNone())
	{
		Builder.Append(TEXT("Function: "));
		Builder.Append(InBinding.SourceFunction.GetDisplayName());
		if (const UObject* Asset = InBinding.SourceFunction.GetObject())
		{
			Builder.Append(TEXT("\nAsset: "));
			Builder.Append(Asset->GetPathName());
		}
	}
	else if (!InBinding.SourceVariable.IsNone())
	{
		Builder.Append(TEXT("Variable: "));
		Builder.Append(InBinding.SourceVariable.GetName().ToString());
		if (InBinding.SourceType == EUAFBindingSourceType::SubProperty && InBinding.SubPropertyPath.NumSegments() > 0)
		{
			Builder.Append(TEXT("."));
			Builder.Append(CachedSubPropertyDisplayPath.IsEmpty() ? InBinding.SubPropertyPath.ToString() : CachedSubPropertyDisplayPath);
		}
		if (const UObject* Asset = InBinding.SourceVariable.GetObject())
		{
			Builder.Append(TEXT("\nAsset: "));
			Builder.Append(Asset->GetPathName());
		}
	}

	if (CachedValidationResult != UE::UAF::UncookedOnly::EBindingValidationResult::Valid)
	{
		if (Builder.Len() > 0)
		{
			Builder.Append(LINE_TERMINATOR);
			Builder.Append(LINE_TERMINATOR);
		}
		Builder.Append(UE::UAF::UncookedOnly::BindingPropertyUtils::Validation::ResultToText(CachedValidationResult).ToString());
	}

	return FText::FromString(Builder.ToString());
}

void FBindableValueCustomization::StampEnumClassOnSelection(UEnum* InEnumClass)
{
	if (!PropertyHandle.IsValid() || InEnumClass == nullptr)
	{
		return;
	}

	ForEachBindableValue<FBindableEnum>(PropertyHandle, [InEnumClass](FBindableEnum& Bindable) -> bool
	{
		Bindable.SetEnumClass(InEnumClass);
		return true;
	});
}

const FBindableValueBase* FBindableValueCustomization::GetFirstBindable() const
{
	const FBindableValueBase* Result = nullptr;
	ForEachConstBindableValue(PropertyHandle, [&Result](const FBindableValueBase& Bindable) -> bool
	{
		Result = &Bindable;
		return false;
	});

	return Result;
}

const FUAFPropertyBinding* FBindableValueCustomization::GetFirstBinding() const
{
	const FBindableValueBase* Bindable = GetFirstBindable();
	return Bindable != nullptr ? Bindable->GetBinding() : nullptr;
}

FText FBindableValueCustomization::GetBindingDisplayName() const
{
	const FUAFPropertyBinding* Binding = GetFirstBinding();
	if (Binding == nullptr)
	{
		return FText::GetEmpty();
	}

	if (Binding->SourceType == EUAFBindingSourceType::Function && !Binding->SourceFunction.IsNone())
	{
		// Resolved name from GUID lookup (handles renames); fall back to the legacy EventName for data without a GUID.
		if (!CachedFunctionDisplayName.IsNone())
		{
			return FText::FromName(CachedFunctionDisplayName);
		}

		FString Name = Binding->SourceFunction.GetEventName().ToString();
		Name.RemoveFromStart(UE::UAF::InternalFunctionPrefix);

		return FText::FromString(Name);
	}

	if (!Binding->SourceVariable.IsNone())
	{
		FString DisplayName = Binding->SourceVariable.GetName().ToString();
		if (Binding->SourceType == EUAFBindingSourceType::SubProperty && Binding->SubPropertyPath.NumSegments() > 0)
		{
			DisplayName += TEXT(".") + (CachedSubPropertyDisplayPath.IsEmpty() ? Binding->SubPropertyPath.ToString() : CachedSubPropertyDisplayPath);
		}

		return FText::FromString(DisplayName);
	}

	return FText::GetEmpty();
}

const FSlateBrush* FBindableValueCustomization::GetBindingTypeIconBrush() const
{
	return FBlueprintEditorUtils::GetIconFromPin(UncookedOnly::FUtils::GetPinTypeFromParamType(GetBindableParamType()), true);
}

FSlateColor FBindableValueCustomization::GetBindingTypeColor() const
{
	return GetDefault<UEdGraphSchema_K2>()->GetPinTypeColor(UncookedOnly::FUtils::GetPinTypeFromParamType(GetBindableParamType()));
}

bool FBindableValueCustomization::IsBindingFunction() const
{
	const FUAFPropertyBinding* Binding = GetFirstBinding();
	return Binding != nullptr && Binding->SourceType == EUAFBindingSourceType::Function && !Binding->SourceFunction.IsNone();
}

bool FBindableValueCustomization::IsBindingExternal() const
{
	// Check owning outer asset on the first found binding, to see if != BindableValue owning asset
	const FUAFPropertyBinding* Binding = GetFirstBinding();
	if (Binding == nullptr)
	{
		return false;
	}

	const UObject* SourceAsset = Binding->GetSourceObject();
	return SourceAsset != nullptr && SourceAsset != CurrentRigVMAsset.Get();
}

bool FBindableValueCustomization::IsBindingCoerced() const
{
	const bool bValidCachedValidationResult = CachedValidationResult == UncookedOnly::EBindingValidationResult::Valid;
	
	const FAnimNextParamType TargetType = GetBindableParamType();
	const bool bValidTargetValueType = TargetType.IsValid();
	const bool bValidSourceValueType = CachedBindingSourceType.IsValid();

	const bool bDoesTargetToSourceValueTypeNeedCoercion = UE::UAF::FParamUtils::GetCompatibility(TargetType, CachedBindingSourceType).Compatibility == UE::UAF::EParamCompatibility::Incompatible_DataLoss;
	const bool bIsSpecificCoercionPairIgnored = GetDefault<UUAFEditorProjectSettings>()->IsCoercionWarningExcluded(TargetType.GetValueType(), CachedBindingSourceType.GetValueType());

	return bValidCachedValidationResult && bValidTargetValueType && bValidSourceValueType && bDoesTargetToSourceValueTypeNeedCoercion  && !bIsSpecificCoercionPairIgnored;
}

const FSlateBrush* FBindableValueCustomization::GetBindingIndicatorBrush() const
{
	// Invalid underlying struct type on FBindableStruct
	if ((IsBindableA<FBindableStruct>() && !HasValidBindableStructType()) || CachedValidationResult != UncookedOnly::EBindingValidationResult::Valid)
	{
		return FAppStyle::GetBrush(TEXT("Icons.Warning"));
	}

	if (!HasBinding())
	{
		return GetBindingTypeIconBrush();
	}

	if (IsBindingCoerced())
	{
		return FAppStyle::GetBrush(TEXT("Icons.Convert"));
	}

	return nullptr;
}

FSlateColor FBindableValueCustomization::GetBindingIndicatorColor() const
{
	if ((IsBindableA<FBindableStruct>() && !HasValidBindableStructType()) || CachedValidationResult != UncookedOnly::EBindingValidationResult::Valid)
	{
		return FSlateColor(FStyleColors::Warning);
	}

	if (!HasBinding())
	{
		return GetBindingTypeColor();
	}

	if (IsBindingCoerced())
	{
		return GetDefault<UUAFEditorUserSettings>()->GetCoercionGlyphColor(CachedBindingSourceType);
	}

	return FSlateColor::UseForeground();
}

FText FBindableValueCustomization::GetBindingIndicatorTooltip() const
{
	if (IsBindableA<FBindableStruct>() && !HasValidBindableStructType())
	{
		return LOCTEXT("LozengeNoStructTypeTooltip", "This FBindableStruct has no struct type. Set one via the owning node's constructor or the meta=(BindableStructType=\"...\") tag.");
	}

	const FAnimNextParamType TargetType = GetBindableParamType();
	if (!HasBinding())
	{
		return FText::Format(LOCTEXT("LozengeIconTypeTooltip", "Type: {0}"), FText::FromString(TargetType.ToString()));
	}

	if (CachedValidationResult != UE::UAF::UncookedOnly::EBindingValidationResult::Valid)
	{
		return UE::UAF::UncookedOnly::BindingPropertyUtils::Validation::ResultToText(CachedValidationResult);
	}

	if (IsBindingCoerced())
	{
		const FText CoercedSourceKind = IsBindingFunction()
			? LOCTEXT("CoercedSourceFunction", "function's return")
			: LOCTEXT("CoercedSourceVariable", "bound variable's");
		return FText::Format(
			LOCTEXT("LozengeCoercedTooltip", "Converts the {0} value from {1} to {2} (possible data loss)"),
			CoercedSourceKind,
			FUtils::GetFriendlyTypeName(CachedBindingSourceType),
			FUtils::GetFriendlyTypeName(TargetType));
	}

	return FText::GetEmpty();
}

void FBindableValueCustomization::RecomputeBindingDisplay()
{
	using namespace UE::UAF::UncookedOnly;

	if (!PropertyHandle.IsValid())
	{
		return;
	}

	const FAnimNextParamType TargetParamType = GetBindableParamType();
	const UObject* UsingAsset = CurrentRigVMAsset.Get();

	EBindingValidationResult ValidationResult = EBindingValidationResult::Valid;
	FName FunctionDisplayName;
	FString SubPropertyDisplayPath;
	FAnimNextParamType BindingSourceType;

	const FUAFPropertyBinding* FirstBinding = GetFirstBinding();
	if (FirstBinding)
	{
		// Cache validation result (invalidated on data/binding changes)
		ValidationResult = BindingPropertyUtils::Validation::ValidatePropertyBinding(*FirstBinding, TargetParamType, UsingAsset, &FunctionDisplayName, &BindingSourceType);

		// Sub-property: resolve the path to authored member names so user-defined-struct members show friendly names.
		if (FirstBinding->SourceType == EUAFBindingSourceType::SubProperty && FirstBinding->SubPropertyPath.NumSegments() > 0)
		{
			const FAnimNextParamType VariableType = UE::UAF::UncookedOnly::FUtils::FindVariableType(FirstBinding->SourceVariable);
			if (const UScriptStruct* VariableStruct = Cast<UScriptStruct>(VariableType.GetValueTypeObject()))
			{
				TArray<FPropertyBindingPathIndirection, TInlineAllocator<16>> Indirections;
				if (FirstBinding->SubPropertyPath.ResolveIndirections(VariableStruct, Indirections, nullptr, /*bHandleRedirects*/ true))
				{
					TArray<FString, TInlineAllocator<16>> Segments;
					for (const FPropertyBindingPathIndirection& Indirection : Indirections)
					{
						if (const FProperty* Property = Indirection.GetProperty())
						{
							Segments.Add(Property->GetAuthoredName());
						}
					}

					SubPropertyDisplayPath = FString::Join(Segments, TEXT("."));
				}
			}
		}

	}

	bMultipleValues = false;
	ForEachConstBindableValue(PropertyHandle, [this, FirstBinding](const FBindableValueBase& Base) -> bool
	{
		const FUAFPropertyBinding* Binding = Base.GetBinding();
		const bool bDivergent = (Binding == nullptr) != (FirstBinding == nullptr) || (Binding != nullptr && *Binding != *FirstBinding);

		if (bDivergent)
		{
			bMultipleValues = true;
			return false;
		}

		return true;
	});

	CachedValidationResult = ValidationResult;
	CachedFunctionDisplayName = FunctionDisplayName;
	CachedBindingSourceType = BindingSourceType;
	CachedSubPropertyDisplayPath = MoveTemp(SubPropertyDisplayPath);
}

void FBindableValueCustomization::HandleAssetRegistryUpdated(const FAssetData& InAssetData)
{
	if (!PropertyHandle.IsValid() || !CurrentRigVMAsset.IsValid())
	{
		return;
	}

	// Filter against bindable owning asset or any bound function its owning asset
	const bool bRelevantARUpdate = [UpdatedPackageName = InAssetData.PackageName, this]()
    { 
		const UUAFRigVMAsset* OwningAsset = CurrentRigVMAsset.Get();
		if (OwningAsset->GetOutermost()->GetFName() == UpdatedPackageName)
        {
        	return true;
        }
        
		if (const FUAFPropertyBinding* Binding = GetFirstBinding())
		{
			const UObject* SourceObject = Binding->GetSourceObject();
			if (SourceObject != nullptr && SourceObject->GetOutermost()->GetFName() == UpdatedPackageName)
			{
				return true;
			}
		}
		
		return false;
    }();

	if (bRelevantARUpdate)
	{
		RecomputeBindingDisplay();
	}
}

void FBindableValueCustomization::HandleGraphModified(ERigVMGraphNotifType InNotifType, URigVMGraph* /*InGraph*/, UObject* /*InSubject*/)
{
	switch (InNotifType)
	{
	case ERigVMGraphNotifType::NodeRemoved:
	case ERigVMGraphNotifType::NodeAdded:
	case ERigVMGraphNotifType::NodeRenamed:
	case ERigVMGraphNotifType::FunctionRenamed:
	case ERigVMGraphNotifType::FunctionAccessChanged:
	case ERigVMGraphNotifType::VariableAdded:
	case ERigVMGraphNotifType::VariableRemoved:
	case ERigVMGraphNotifType::VariableRenamed:
	case ERigVMGraphNotifType::GraphChanged:
		RecomputeBindingDisplay();
		break;
	default:
		break;
	}
}

bool FBindableValueCustomization::HasBinding() const
{
	const FBindableValueBase* Bindable = GetFirstBindable();
	return Bindable != nullptr && Bindable->HasBinding();
}

void FBindableValueCustomization::HandleRemoveBinding()
{
	if (!PropertyHandle.IsValid())
	{
		return;
	}

	// Direct modification (not SetValueFromFormattedString, which fails silently for FStructOnScope-backed handles).
	const FScopedTransaction Transaction(LOCTEXT("ClearBindingTransaction", "Clear Binding"));
	PropertyHandle->NotifyPreChange();
	ForEachBindableValue(PropertyHandle, [](FBindableValueBase& Bindable) -> bool
	{
		Bindable.ClearBinding();
		return true;
	});
	PropertyHandle->NotifyPostChange(EPropertyChangeType::ValueSet);

	RefreshDetailsView();
}

void FBindableValueCustomization::HandleGoToBinding() const
{
	if (!PropertyHandle.IsValid())
	{
		return;
	}

	const FUAFPropertyBinding* Binding = GetFirstBinding();
	const UObject* BindingAsset = Binding ? Binding->GetSourceObject() : nullptr;
	if (Binding && BindingAsset)
	{		
		// In case details customization is running outside a Workspace editor attempt to open a fresh one instead
		TSharedPtr<Workspace::IWorkspaceEditor> TargetWorkspaceEditor = [this, BindingAsset]()
		{
			if (WeakWorkspaceEditor.IsValid())
			{
				return WeakWorkspaceEditor.Pin();
			}

			Workspace::IWorkspaceEditorModule& WorkspaceModule = FModuleManager::LoadModuleChecked<Workspace::IWorkspaceEditorModule>("WorkspaceEditor");
			if (Workspace::IWorkspaceEditor* Opened = WorkspaceModule.OpenWorkspaceForObject(const_cast<UObject*>(BindingAsset), Workspace::EOpenWorkspaceMethod::Default, UAnimNextWorkspaceFactory::StaticClass()))
			{
				return StaticCastSharedPtr<Workspace::IWorkspaceEditor>(Opened->AsShared().ToSharedPtr());
			}

			return TSharedPtr<Workspace::IWorkspaceEditor>();
		}();

		if (TargetWorkspaceEditor.IsValid())
		{
			const bool bIsValidBoundFunction = Binding->SourceType == EUAFBindingSourceType::Function && !Binding->SourceFunction.IsNone();
			if (bIsValidBoundFunction)
			{
				const FRigVMGraphFunctionHeader Header = UncookedOnly::FUtils::ResolveFunctionHeader(Binding->SourceFunction);
				if (Header.IsValid())
				{
					if (IRigVMClientHost* Host = Cast<IRigVMClientHost>(Header.GetFunctionHostObject().GetObject()))
					{
						if (URigVMFunctionLibrary* Library = Host->GetLocalFunctionLibrary())
						{
							if (URigVMLibraryNode* FunctionNode = Library->FindFunction(Header.Name))
							{
								FUtils::OpenFunctionInWorkspace(TargetWorkspaceEditor.ToSharedRef(), FunctionNode);
							}
						}
					}
				}
			}
			else
			{
				FUtils::OpenAssetInWorkspace(TargetWorkspaceEditor.ToSharedRef(), const_cast<UObject*>(BindingAsset));
			}
		}
	}
}

const UScriptStruct* FBindableValueCustomization::GetBindableValueScriptStruct() const
{
	const FStructProperty* StructProperty = PropertyHandle.IsValid() ? CastField<FStructProperty>(PropertyHandle->GetProperty()) : nullptr;
	return StructProperty != nullptr ? StructProperty->Struct : nullptr;
}

const UScriptStruct* FBindableValueCustomization::GetBindableStructType() const
{
	const FBindableStruct* BindableStruct = GetFirstTypedBindable<FBindableStruct>();
	return BindableStruct && BindableStruct->GetStructClass() ? BindableStruct->GetStructClass() : ResolveTypeFromMetaTag<UScriptStruct>(PropertyHandle, BindableStructTypeMetaKey);
}

bool FBindableValueCustomization::HasValidBindableStructType() const
{
	const FBindableStruct* BindableStruct = GetFirstTypedBindable<FBindableStruct>();
	return GetBindableStructType() || (BindableStruct && BindableStruct->GetConstantValue().IsValid());
}

const UClass* FBindableValueCustomization::GetBindableObjectClass() const
{
	const FBindableObject* BindableObject = GetFirstTypedBindable<FBindableObject>();
	return BindableObject && BindableObject->GetObjectClass() ? BindableObject->GetObjectClass() : ResolveTypeFromMetaTag<UClass>(PropertyHandle, BindableObjectTypeMetaKey);
}

const UEnum* FBindableValueCustomization::GetBindableEnumClass() const
{
	const FBindableEnum* BindableEnum = GetFirstTypedBindable<FBindableEnum>();
	return BindableEnum ? BindableEnum->GetEnumClass() : nullptr;
}

TSharedRef<SWidget> FBindableValueCustomization::BuildConstantValueWidget()
{
	const UScriptStruct* BindableType = GetBindableValueScriptStruct();

	TSharedRef<SWidget> ConstantWidget = SNullWidget::NullWidget;

	if (IsBindableA<FBindableEnum>())
	{
		if (const UEnum* EnumClass = GetBindableEnumClass())
		{
			// Match the UENUM property editor row
			ConstantWidget = SNew(SEnumComboBox, EnumClass)
				.ContentPadding(FMargin(2.f, 0.f))
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.CurrentValue_Lambda([Handle = ConstantValueHandle]() -> int32
				{
					int32 Value = 0;
					Handle->GetValue(Value);
					return Value;
				})
				.OnEnumSelectionChanged_Lambda([Handle = PropertyHandle, StructType = BindableType](int32 NewValue, ESelectInfo::Type)
				{
					FString TextValue;
					ForEachConstBindableValue<FBindableEnum>(Handle,
						[&TextValue, NewValue, StructType](const FBindableEnum& BindableEnum) -> bool
						{
							FStructOnScope CopyBuf(StructType);
							StructType->CopyScriptStruct(CopyBuf.GetStructMemory(), &BindableEnum);
							static_cast<FBindableEnum*>(static_cast<void*>(CopyBuf.GetStructMemory()))->SetConstantValue(NewValue);

							StructType->ExportText(TextValue, CopyBuf.GetStructMemory(), CopyBuf.GetStructMemory(), nullptr, 0, nullptr, /*bAllowNativeOverride=*/true);
							return false;
						});

					Handle->SetValueFromFormattedString(TextValue);
				});
		}
	}
	else if (BindableType == FBindableStruct::StaticStruct())
	{
		if (const UScriptStruct* EffectiveType = GetBindableStructType())
		{
			// FBindableStruct with known type: show type name label
			ConstantWidget = SNew(STextBlock).Text(EffectiveType->GetDisplayNameText());
		}
	}
	else if (BindableType == FBindableObject::StaticStruct())
	{
		// Array elements fall back to the meta-tag class when ObjectClass isn't set.
		const UClass* EffectiveClass = GetBindableObjectClass();

		const bool bShowThumbnail = !PropertyHandle->HasMetaData(TEXT("DisplayThumbnail")) || PropertyHandle->GetBoolMetaData(TEXT("DisplayThumbnail"));
		ConstantWidget = SNew(SObjectPropertyEntryBox)
			.PropertyHandle(ConstantValueHandle)
			.AllowedClass(EffectiveClass ? EffectiveClass : UObject::StaticClass())
			.DisplayThumbnail(bShowThumbnail);
	}
	else if (BindableType == FBindableContainer::StaticStruct())
	{
		// The elements are edited in the child rows; the header summarizes the declared type and element count
		ConstantWidget = SNew(STextBlock)
			.Font(IDetailLayoutBuilder::GetDetailFont())
			.Text_Lambda([this]() -> FText
			{
				const FBindableContainer* Container = GetFirstTypedBindable<FBindableContainer>();
				if (Container == nullptr || !Container->GetValueType().IsValid())
				{
					return LOCTEXT("ContainerUntyped", "No container type declared");
				}

				// Blueprint's type wording, e.g. "Array of Object References"
				const FText TypeText = FUtils::GetFriendlyTypeName(Container->GetValueType());
				if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Container->GetValueProperty()))
				{
					const FScriptArrayHelper Helper(ArrayProperty, Container->GetConstantValueMemory());
					return FText::Format(LOCTEXT("ContainerArraySummary", "{0} ({1} {1}|plural(one=element,other=elements))"), TypeText, Helper.Num());
				}
				return TypeText;
			});
	}
	else
	{
		ConstantWidget = ConstantValueHandle->CreatePropertyValueWidgetWithCustomization(nullptr);
	}

	return ConstantWidget;
}

void FBindableValueCustomization::GatherContextObjects(TArray<TWeakObjectPtr<UObject>>& OutObjects) const
{
	if (PropertyUtilities.IsValid())
	{
		OutObjects = PropertyUtilities->GetSelectedObjects();
	}

	// When the host supplies no property utilities, resolve the owning asset from the handle's outer objects instead.
	if (OutObjects.IsEmpty() && PropertyHandle.IsValid())
	{
		TArray<UObject*> OuterObjects;
		PropertyHandle->GetOuterObjects(OuterObjects);
		for (UObject* OuterObject : OuterObjects)
		{
			OutObjects.Add(OuterObject);
		}
	}
}

void FBindableValueCustomization::ResolveCurrentRigVMAsset()
{
	// First-wins and sticky: keep the asset resolved on the initial customization across later refreshes.
	if (CurrentRigVMAsset.IsValid())
	{
		return;
	}

	TArray<TWeakObjectPtr<UObject>> Objects;
	GatherContextObjects(Objects);

	for (const TWeakObjectPtr<UObject>& WeakObject : Objects)
	{
		UObject* Object = WeakObject.Get();
		if (!Object)
		{
			continue;
		}

		if (UUAFRigVMAsset* Asset = Cast<UUAFRigVMAsset>(Object))
		{
			CurrentRigVMAsset = Asset;
			return;
		}

		if (UUAFRigVMAsset* OuterAsset = Object->GetTypedOuter<UUAFRigVMAsset>())
		{
			CurrentRigVMAsset = OuterAsset;
			return;
		}
	}
}

void FBindableValueCustomization::CollectContextFilterAssets()
{
	TArray<TWeakObjectPtr<UObject>> Objects;
	GatherContextObjects(Objects);

	for (const TWeakObjectPtr<UObject>& WeakObject : Objects)
	{
		UObject* Object = WeakObject.Get();
		if (!Object)
		{
			continue;
		}

		if (UUAFRigVMAsset* Asset = Cast<UUAFRigVMAsset>(Object))
		{
			ContextFilterAssets.AddUnique(Asset);
		}

		if (UUAFRigVMAsset* OuterAsset = Object->GetTypedOuter<UUAFRigVMAsset>())
		{
			ContextFilterAssets.AddUnique(OuterAsset);
		}
	}

	TArray<TWeakObjectPtr<const UUAFRigVMAsset>> ReferencedAssets;
	for (const TWeakObjectPtr<const UUAFRigVMAsset>& WeakAsset : ContextFilterAssets)
	{
		if (const UUAFRigVMAsset* Asset = WeakAsset.Get())
		{
			for (const UUAFRigVMAsset* Referenced : Asset->GetReferencedVariableAssets())
			{
				ReferencedAssets.Add(Referenced);
			}
		}
	}

	for (const TWeakObjectPtr<const UUAFRigVMAsset>& ReferencedAsset : ReferencedAssets)
	{
		ContextFilterAssets.AddUnique(ReferencedAsset);
	}
}

FAnimNextParamType FBindableValueCustomization::GetBindableParamType() const
{
	// Resolves a bindable's target FAnimNextParamType: scalar/math from the type, enum/struct/object from underlying dynamic typing, tag classes as the array-element fallback.
	using EValueType = EPropertyBagPropertyType;
	using EContainerType = EPropertyBagContainerType;

	const UScriptStruct* BindableStructType = GetBindableValueScriptStruct();
	if (!BindableStructType)
	{
		return FAnimNextParamType();
	}

	// FBindableObject resolves via the tag-aware accessor: array elements carry the class only in the meta tag,
	// and the shared GetBindableValueType would fall back to UObject and lose that. So resolve it before delegating.
	if (IsBindableA<FBindableObject>())
	{
		const UClass* ObjClass = GetBindableObjectClass();
		return FAnimNextParamType(EValueType::Object, EContainerType::None, ObjClass ? ObjClass : UObject::StaticClass());
	}

	// Scalar / math / enum / struct resolve from the first selected instance's runtime type.
	const FAnimNextParamType InstanceType = FBindableValueBase::GetBindableValueType(BindableStructType, GetFirstBindable());
	if (InstanceType.IsValid())
	{
		return InstanceType;
	}

	// Array-element FBindableStruct has no instance discriminator (null StructClass, empty ConstantValue); fall back to the meta tag.
	if (IsBindableA<FBindableStruct>())
	{
		if (const UScriptStruct* TagStruct = GetBindableStructType())
		{
			return FAnimNextParamType(EValueType::Struct, EContainerType::None, TagStruct);
		}
	}

	return FAnimNextParamType();
}

void FBindableValueCustomization::RefreshDetailsView() const
{
	if (PropertyUtilities.IsValid())
	{
		PropertyUtilities->RequestForceRefresh();
	}
}

void FBindableValueCustomization::SubscribeToRigVMAssetChanges()
{
	// Some changes are not covered by AR-data updates so we subscribe directly to RigVM client host modified delegate
	TSet<const UObject*> SubscribedEditorDatas;
	auto SubscribeToModified = [this, &SubscribedEditorDatas](const UUAFRigVMAsset* InAsset)
	{
		if (InAsset == nullptr)
		{
			return;
		}

		UUAFRigVMAssetEditorData* EditorData = UncookedOnly::FUtils::GetEditorData(const_cast<UUAFRigVMAsset*>(InAsset));
		if (EditorData == nullptr || SubscribedEditorDatas.Contains(EditorData))
		{
			return;
		}

		SubscribedEditorDatas.Add(EditorData);
		if (IRigVMClientHost* ClientHost = Cast<IRigVMClientHost>(EditorData))
		{
			ClientHost->OnModified().RemoveAll(this);
			ClientHost->OnModified().AddSP(this, &FBindableValueCustomization::HandleGraphModified);
		}
	};

	SubscribeToModified(CurrentRigVMAsset.Get());
	ForEachConstBindableValue(PropertyHandle, [&SubscribeToModified](const FBindableValueBase& Bindable) -> bool
	{
		if (const FUAFPropertyBinding* Binding = Bindable.GetBinding())
		{
			const UObject* SourceObject = Binding->GetSourceObject();
			SubscribeToModified(Cast<UUAFRigVMAsset>(SourceObject));
		}
		return true;
	});
}

void FBindableValueCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> InPropertyHandle, FDetailWidgetRow& InHeaderRow, IPropertyTypeCustomizationUtils& InCustomizationUtils)
{
	PropertyHandle = InPropertyHandle;
	PropertyUtilities = InCustomizationUtils.GetPropertyUtilities();
	ResolveCurrentRigVMAsset();

	const UScriptStruct* BindableStructType = GetBindableValueScriptStruct();
	if (BindableStructType == nullptr)
	{
		return;
	}
	
	// React to AR changes and any RigVM notifications
	SubscribeToRigVMAssetChanges();
	if (IAssetRegistry* AssetRegistry = IAssetRegistry::Get())
	{
		OnAssetUpdatedHandle = AssetRegistry->OnAssetUpdated().AddSP(this, &FBindableValueCustomization::HandleAssetRegistryUpdated);
	}

	bHasRequiredBindingMetadataTag = PropertyHandle->HasMetaData(TEXT("RequireBinding"));

	// Element-type restriction for TArray<FBindableStruct>/TArray<FBindableObject>. Array elements are
	// default-constructed (null StructClass/ObjectClass), so the type must come from a property meta tag.
	// HasMetaData/GetMetaData on an element handle transparently reads from the parent array property. The struct
	// and object tags are mutually exclusive, so only the one matching the bindable type is resolved.
	if (IsBindableA<FBindableStruct>())
	{
		UScriptStruct* StructBasedMetadataBindableType = ResolveTypeFromMetaTag<UScriptStruct>(PropertyHandle, BindableStructTypeMetaKey);

		// Align StructClass + constant to the effective type; SetStructClass reports no change when already matching,
		// so ApplyBindableViaFormattedString only writes (and notifies) when something actually changes.
		ApplyBindableViaFormattedString<FBindableStruct>([StructBasedMetadataBindableType](FBindableStruct* CopyData) -> bool
		{
			UScriptStruct* EffectiveClass = CopyData->GetStructClass() ? CopyData->GetStructClass() : StructBasedMetadataBindableType;
			return CopyData->SetStructClass(EffectiveClass);
		});
	}
	else if (IsBindableA<FBindableObject>())
	{
		// FBindableObject array elements: stamp ObjectClass from the meta tag so the object picker (AllowedClass) and
		// the runtime GetValue<T> check are restricted like a single property; a no-op when ObjectClass is already set.
		if (UClass* ClassBasedMetadataBindableType = ResolveTypeFromMetaTag<UClass>(PropertyHandle, BindableObjectTypeMetaKey))
		{
			ApplyBindableViaFormattedString<FBindableObject>([ClassBasedMetadataBindableType](FBindableObject* CopyData) -> bool
			{
				UClass* EffectiveClass = CopyData->GetObjectClass() ? CopyData->GetObjectClass() : ClassBasedMetadataBindableType;
				return CopyData->SetObjectClass(EffectiveClass);
			});
		}
	}

	// Cache any costly display data to prevent per-frame computations
	RecomputeBindingDisplay();

	const FAnimNextParamType TargetParamType = GetBindableParamType();

	// Sets a binding by modifying raw data directly and firing a property change notification
	auto SetBindingDirect = [this](TSharedPtr<IPropertyHandle> Handle, const FUAFPropertyBinding& InBinding)
	{
		const FScopedTransaction Transaction(LOCTEXT("SetBindingTransaction", "Set Binding"));
	
		// Any cross-asset variable source needs promotion, not only shared-variables assets:
		// a Local variable of a module/system picked (or dropped) here would otherwise bind
		// but never resolve at runtime
		const UUAFRigVMAsset* SourceVariableAsset = Cast<UUAFRigVMAsset>(InBinding.SourceVariable.GetObject());
		if (SourceVariableAsset && CurrentRigVMAsset.IsValid() && SourceVariableAsset != CurrentRigVMAsset.Get())
		{
			// Promote variable to public if necessary
			UncookedOnly::FUtils::EnsureVariableIsPublic(UncookedOnly::FUtils::GetEditorData<UUAFRigVMAssetEditorData>(SourceVariableAsset), InBinding.SourceVariable.GetName());
			// Introduce shared variables reference if required
			if (const UUAFSharedVariables* SourceSharedVariables = Cast<UUAFSharedVariables>(SourceVariableAsset))
			{
				UncookedOnly::FUtils::EnsureSharedVariableDependency(UncookedOnly::FUtils::GetEditorData<UUAFRigVMAssetEditorData>(CurrentRigVMAsset.Get()), SourceSharedVariables);
			}
		}
	
		// Promote function to public if necessary
		const UObject* SourceFunctionOwner = InBinding.SourceFunction.GetObject();
		if (SourceFunctionOwner && SourceFunctionOwner != CurrentRigVMAsset.Get())
		{
			UncookedOnly::FUtils::EnsureFunctionIsPublic(InBinding.SourceFunction);
		}

		Handle->NotifyPreChange();
		ForEachBindableValue(Handle, [&InBinding](FBindableValueBase& Bindable) -> bool
		{
			Bindable.SetBinding(InBinding);
			return true;
		});
		Handle->NotifyPostChange(EPropertyChangeType::ValueSet);
		
		RefreshDetailsView();
	};

	FVariablePickerArgs PickerArgs;
	{
		if (TargetParamType.IsValid() && ShouldApplyPickerTypeFilter(BindableStructType, bHasRequiredBindingMetadataTag))
		{
			PickerArgs.CompatibleTypes = { TargetParamType };
		}

		// Filter out non-enum variable types in case of a FBindableEnum
		if (IsBindableA<FBindableEnum>())
		{
			PickerArgs.OnFilterVariableType = FOnFilterVariableType::CreateLambda([](const FAnimNextParamType& InType) -> EFilterVariableResult
			{
				return InType.GetValueType() == EPropertyBagPropertyType::Enum ? EFilterVariableResult::Include : EFilterVariableResult::Exclude;
			});

			// Enums have multiple types, so generally allow for struct expansion so they can be reached (We can't filter by type)
			PickerArgs.bAllowStructExpansion = true;
		}

		// Write a Variable binding.
		PickerArgs.OnVariablePicked = FOnVariablePicked::CreateSPLambda(this, [this, SetBindingDirect](const FAnimNextSoftVariableReference& SoftRef, const FAnimNextParamType& Type)
		{
			// Stamp EnumClass on the raw data BEFORE the notify from SetBindingDirect fires any post-edit notifies
			if (IsBindableA<FBindableEnum>() && Type.IsValid())
			{
				StampEnumClassOnSelection(const_cast<UEnum*>(Cast<UEnum>(Type.GetValueTypeObject())));
			}

			FUAFPropertyBinding NewBinding;
			NewBinding.SourceType = EUAFBindingSourceType::Variable;
			NewBinding.SourceVariable = FAnimNextVariableReference(SoftRef);
			SetBindingDirect(PropertyHandle, NewBinding);

		});

		// Write a SubProperty binding.
		PickerArgs.OnSubPropertyVariablePicked = FOnSubPropertyVariablePicked::CreateSPLambda(this, [this, SetBindingDirect](const FAnimNextSoftVariableReference& TopVarRef, const TArray<FName>& SubPropertyPath, const FAnimNextParamType& LeafType)
		{
			if (IsBindableA<FBindableEnum>() && LeafType.IsValid())
			{
				StampEnumClassOnSelection(const_cast<UEnum*>(Cast<UEnum>(LeafType.GetValueTypeObject())));
			}

			FUAFPropertyBinding NewBinding;
			NewBinding.SourceType = EUAFBindingSourceType::SubProperty;
			NewBinding.SourceVariable = FAnimNextVariableReference(TopVarRef);
			for (const FName& Seg : SubPropertyPath)
			{
				NewBinding.SubPropertyPath.AddPathSegment(Seg);
			}
			SetBindingDirect(PropertyHandle, NewBinding);

			FSlateApplication::Get().DismissAllMenus();
		});

		// Resolve the current asset, then populate the context-filter list (selected/outer assets + their referenced variable assets).
		CollectContextFilterAssets();
		if (ContextFilterAssets.Num() > 0)
		{
			PickerArgs.OnIsContextSensitive = FOnIsContextSensitive::CreateSPLambda(this, [this]() -> bool
			{
				return bIsContextSensitive;
			});

			PickerArgs.OnContextSensitivityChanged = FOnContextSensitivityChanged::CreateSPLambda(this, [this](bool bInIsContextSensitive)
			{
				bIsContextSensitive = bInIsContextSensitive;
			});

			PickerArgs.OnGetIncludeExcludeFilter = FOnGetIncludeExcludeFilter::CreateSPLambda(this, [this](EAnimNextExportedVariableFlags& OutFlagInclusionFilter, EAnimNextExportedVariableFlags& OutFlagExclusionFilter)
			{
				if (bIsContextSensitive && ContextFilterAssets.Num() > 0)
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

			PickerArgs.OnFilterVariable = FOnFilterVariable::CreateSPLambda(this, [this](const FAnimNextSoftVariableReference& InVariableReference) -> EFilterVariableResult
			{
				if (!bIsContextSensitive || ContextFilterAssets.Num() == 0)
				{
					return EFilterVariableResult::Include;
				}

				for (const TWeakObjectPtr<const UUAFRigVMAsset>& WeakFilterAsset : ContextFilterAssets)
				{
					if (const UUAFRigVMAsset* FilterAsset = WeakFilterAsset.Get())
					{
						if (InVariableReference.GetSoftObjectPath() == FSoftObjectPath(FilterAsset))
						{
							return EFilterVariableResult::Include;
						}
					}
				}

				return EFilterVariableResult::Exclude;
			});
		}
	}

	// Generate the widget representing the ConstantValue part of a FBindableValue type
	TSharedRef<SWidget> ConstantWidget = SNullWidget::NullWidget;
	ConstantValueHandle = PropertyHandle->GetChildHandle(FName("ConstantValue"));
	if (ConstantValueHandle.IsValid())
	{
		// Forwards any UProperty and runtime metadata to the constant value handle
		if (const FProperty* OuterProperty = PropertyHandle->GetMetaDataProperty())
		{
			if (const TMap<FName, FString>* MetaDataMap = OuterProperty->GetMetaDataMap())
			{
				for (const TPair<FName, FString>& Entry : *MetaDataMap)
				{
					ConstantValueHandle->SetInstanceMetaData(Entry.Key, Entry.Value);
				}
			}
		}
		if (const TMap<FName, FString>* InstanceMap = PropertyHandle->GetInstanceMetaDataMap())
		{
			for (const TPair<FName, FString>& Entry : *InstanceMap)
			{
				ConstantValueHandle->SetInstanceMetaData(Entry.Key, Entry.Value);
			}
		}

		ConstantWidget = BuildConstantValueWidget();
		
		// When the constant value changes through the widget, also notify the parent FBindable(struct) property
		ConstantValueHandle->SetOnPropertyValuePreChange(FSimpleDelegate::CreateSPLambda(this, [this]()
		{
			PropertyHandle->NotifyPreChange();
		}));
		ConstantValueHandle->SetOnPropertyValueChanged(FSimpleDelegate::CreateSPLambda(this, [this]()
		{
			PropertyHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
		}));
	}

	// Generate the custom row widgets
	InHeaderRow.NameContent()
	[
		PropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	.HAlign(HAlign_Fill)
	[
		SNew(SBindableValueDropTarget)
		.TargetType(TargetParamType)
		.BindableStruct(BindableStructType)
		.UsingAsset(CurrentRigVMAsset)
		.OnBindingDropped(SBindableValueDropTarget::FOnBindingDropped::CreateSPLambda(this, [this, SetBindingDirect, BindableStructType](const FUAFPropertyBinding& InBinding)
		{
			// Sync up enum class as pre-change
			if (IsBindableA<FBindableEnum>())
			{
				const FAnimNextParamType SourceType = UncookedOnly::BindingPropertyUtils::Validation::GetBindingValueType(InBinding);
				if (UEnum* EnumClass = const_cast<UEnum*>(Cast<UEnum>(SourceType.GetValueTypeObject())))
				{
					StampEnumClassOnSelection(EnumClass);
				}
			}

			SetBindingDirect(PropertyHandle, InBinding);
		}))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillContentWidth(1.f)
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.Clipping(EWidgetClipping::ClipToBounds)
				.MinDesiredWidth(150.f)
				.Visibility_Lambda([this]() -> EVisibility
				{
					// Hide constant value in case binding is set (or required according to UProperty metadata)
					return (bHasRequiredBindingMetadataTag || HasBinding()) ? EVisibility::Collapsed : EVisibility::Visible;
				})
				[
					ConstantWidget
				]
			]

			// Combo-button as the binding (variable/function) picker, full-row in case of bHasRequiredBindingMetadataTag otherwise shown to the right off ConstantWidget
			+ SHorizontalBox::Slot()
			.FillContentWidth(1.f)
			.MinWidth(BindingPickerMinWidth)
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.MinDesiredWidth(BindingPickerMinWidth)
				.HAlign(bHasRequiredBindingMetadataTag || HasBinding() ? HAlign_Fill : HAlign_Right)
				[
					SNew(SComboButton)
					.ComboButtonStyle(FAppStyle::Get(), bHasRequiredBindingMetadataTag ? "ComboButton" : "SimpleComboButton")
					.ContentPadding(1.f)
					.ToolTipText_Lambda([this]() -> FText
					{
						if (bMultipleValues)
						{
							return LOCTEXT("LozengeMultipleValues", "Multiple Values");
						}

						FText Result;
						if (const FUAFPropertyBinding* PropertyBinding = GetFirstBinding())
						{
							Result = BuildBindingTooltip(*PropertyBinding);
						}

						return Result;
					})
					.ButtonContent()
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(0.f, 0.f, 2.f, 0.f)
						[
							SNew(SImage)
							.Image_Lambda([this]() -> const FSlateBrush*
							{
								return IsBindingFunction() ? FAppStyle::GetBrush(TEXT("GraphEditor.Function_16x")) : GetBindingTypeIconBrush();
							})
							.ColorAndOpacity_Lambda([this]() -> FSlateColor
							{
								return GetBindingTypeColor();
							})
							.ToolTipText(FText::Format(LOCTEXT("LozengeIconTypeTooltip", "Type: {0}"), FText::FromString(TargetParamType.ToString())))
							.Visibility_Lambda([this]() -> EVisibility
							{
								// Only visible when bound, otherwise type widget is already shown right off the binding label
								return (!bMultipleValues && HasBinding()) ? EVisibility::Visible : EVisibility::Collapsed;
							})
						]
						// Binding-locality iconography  a link glyph for a shared (cross-asset) source, or a bullet-point for a local (same-asset) source (either is shown according to user editor setting)
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(4.f, 0.f, 1.f, 0.f)
						[
							SNew(SImage)
							.Image_Lambda([]() -> const FSlateBrush*
							{
								return GetDefault<UUAFEditorUserSettings>()->bMarkLocalBindings ? FAppStyle::GetBrush("Icons.BulletPoint") : FUAFStyle::Get().GetBrush("BindableValue.ExternalLink");
							})
							// Match the detail text height so the marker reads as inline with the binding label
							.DesiredSizeOverride(FVector2D(FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->GetMaxCharacterHeight(IDetailLayoutBuilder::GetDetailFont())))
							.ColorAndOpacity(FSlateColor::UseForeground())
							.ToolTipText_Lambda([]() -> FText
							{
								return GetDefault<UUAFEditorUserSettings>()->bMarkLocalBindings 
									? LOCTEXT("LozengeLocalTooltip", "Bound to a source in this asset")
									: LOCTEXT("LozengeExternalTooltip", "Bound to a source in another asset");
							})
							.Visibility_Lambda([this]() -> EVisibility
							{
								// Only mark an actual binding (in mark-local mode !IsBindingExternal() is also true when unbound).
								if (bMultipleValues || !HasBinding())
								{
									return EVisibility::Collapsed;
								}
								
								const bool bShow = GetDefault<UUAFEditorUserSettings>()->bMarkLocalBindings ? !IsBindingExternal() : IsBindingExternal();
								return bShow ? EVisibility::Visible : EVisibility::Collapsed;
							})
						]
						// Binding label
						+ SHorizontalBox::Slot()
						.FillWidth(1.f)
						.VAlign(VAlign_Center)
						.HAlign(HAlign_Left)
						.Padding(2.f, 0.f, 0.f, 0.f)
						[
							SNew(STextBlock)
							.Font(IDetailLayoutBuilder::GetDetailFont())
							.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
							.Text_Lambda([this]() -> FText
							{
								if (bMultipleValues)
								{
									return LOCTEXT("LozengeMultipleValues", "Multiple Values");
								}

								return GetBindingDisplayName();
							})
						]
						// Slot for type/warning/coercion iconography
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(4.f, 0.f, 2.f, 0.f)
						[
							SNew(SBox)
							// Forced to 16px in both dimensions
							.HeightOverride(16.f)
							.WidthOverride(16.f)
							.ToolTipText_Lambda([this]() -> FText
							{
								return GetBindingIndicatorTooltip();
							})
							[
								SNew(SImage)
								.Image_Lambda([this]() -> const FSlateBrush*
								{
									return bMultipleValues ? nullptr : GetBindingIndicatorBrush();
								})
								.ColorAndOpacity_Lambda([this]() -> FSlateColor
								{
									return GetBindingIndicatorColor();
								})
							]
						]
					]
					.OnGetMenuContent_Lambda([this, PickerArgs, SetBindingDirect, TargetParamType]() -> TSharedRef<SWidget>
					{
						TSharedRef<SWidgetSwitcher> Switcher = SNew(SWidgetSwitcher);

						// Variables tab
						Switcher->AddSlot()
						[
							SNew(SVariablePicker)
							.Args(PickerArgs)
						];

						// Functions tab
						Switcher->AddSlot()
						[
							SNew(SRigVMFunctionPicker)
							.CurrentAsset(FAssetData(CurrentRigVMAsset.Get()))
							.AllowNew(false)
							.AllowClear(false)
							.ContentOnly(true)
							.FilterAssets(ContextFilterAssets)
							.IsContextSensitive(bIsContextSensitive)
							.OnFilterFunction_Lambda([TargetParamType](const FRigVMGraphFunctionHeader& InHeader) -> bool
							{
								return UncookedOnly::BindingPropertyUtils::Validation::CanFunctionBindToType(InHeader, TargetParamType);
							})
							.OnRigVMFunctionPicked(FOnRigVMFunctionPicked::CreateSPLambda(this, [this, Handle = PropertyHandle, SetBindingDirect, WeakAsset = CurrentRigVMAsset](const FRigVMGraphFunctionHeader& InHeader)
							{
								if (!InHeader.IsValid())
								{
									return;
								}

								if (const UUAFRigVMAssetEditorData* EditorData = Cast<UUAFRigVMAssetEditorData>(InHeader.LibraryPointer.GetAssetData().GetAsset()))
								{
									const UUAFRigVMAsset* Asset = UncookedOnly::FUtils::GetAsset<UUAFRigVMAsset>(EditorData);
									FUAFPropertyBinding NewBinding;
									NewBinding.SourceType = EUAFBindingSourceType::Function;
									NewBinding.SourceFunction = FAnimNextFunctionReference::FromHeader(InHeader, Asset);
									SetBindingDirect(Handle, NewBinding);
								}
							}))
						];

						// Tabs in the binding-source picker; the value doubles as the switcher slot index.
						enum class EBindingSourceTab : int32
						{
							Variables = 0,
							Functions = 1,
						};

						// Fixed size box containing switcher for Variables/Function tabs
						TSharedRef<SWidget> SourcePicker = SNew(SBox)
						.WidthOverride(400.f)
						.HeightOverride(400.f)
						[
							SNew(SVerticalBox)
							+ SVerticalBox::Slot()
							.AutoHeight()
							.Padding(4.f)
							[
								SNew(SSegmentedControl<EBindingSourceTab>)
								.Value(EBindingSourceTab::Variables)
								.OnValueChanged_Lambda([Switcher](EBindingSourceTab Value)
								{
									Switcher->SetActiveWidgetIndex(static_cast<int32>(Value));
								})
								+SSegmentedControl<EBindingSourceTab>::Slot(EBindingSourceTab::Variables).Text(LOCTEXT("VariablesTab", "Variables"))
								+SSegmentedControl<EBindingSourceTab>::Slot(EBindingSourceTab::Functions).Text(LOCTEXT("FunctionsTab", "Functions"))
							]
							+ SVerticalBox::Slot()
							.FillHeight(1.0f)
							[
								Switcher
							]
						];

						constexpr bool bShouldCloseWindowAfterMenuSelection = true;
						FMenuBuilder MenuBuilder(bShouldCloseWindowAfterMenuSelection, nullptr);

						if (HasBinding())
						{
							MenuBuilder.BeginSection("BindingActions", LOCTEXT("BindingActionsSection", "Binding"));
							{
								MenuBuilder.AddMenuEntry(
									LOCTEXT("GoToBinding", "Go to"),
									LOCTEXT("GoToBindingTooltip", "Open the bound function graph, or the bound variable's owning asset, in this editor"),
									FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Search"),
									FUIAction(FExecuteAction::CreateSP(this, &FBindableValueCustomization::HandleGoToBinding)));
								MenuBuilder.AddMenuEntry(
									LOCTEXT("RemoveBinding", "Remove Binding"),
									LOCTEXT("RemoveBindingTooltip", "Remove the binding from this property"),
									FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.X"),
									FUIAction(FExecuteAction::CreateSP(this, &FBindableValueCustomization::HandleRemoveBinding)));
							}
							MenuBuilder.EndSection();
						}

						MenuBuilder.BeginSection("BindingSource", LOCTEXT("BindingSourceSection", "Bind to"));
						{
							MenuBuilder.AddWidget(SourcePicker, FText::GetEmpty(), /*bNoIndent*/ true, /*bInSearchable*/ false);
						}
						MenuBuilder.EndSection();

						return MenuBuilder.MakeWidget();
					})
				]
			]
		]
	];

	// Right-click "Clear Binding" context menu action on the detail row.
	if (!bHasRequiredBindingMetadataTag)
	{
		InHeaderRow.AddCustomContextMenuAction(
			FUIAction(
				FExecuteAction::CreateSP(this, &FBindableValueCustomization::HandleRemoveBinding), 
				FCanExecuteAction::CreateSP(this, &FBindableValueCustomization::HasBinding)
			),
			LOCTEXT("ClearBindingAction", "Clear Binding"),
			LOCTEXT("ClearBindingActionTooltip", "Remove the variable binding from this property"),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.X")
		);
	}
}

void FBindableValueCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> InPropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	// When binding is mandatory (or there is no valid property handle), there are no constant-value children to expose.
	if (bHasRequiredBindingMetadataTag || !ConstantValueHandle.IsValid())
	{
		return;
	}

	// For FBindableStruct with a known StructClass, expose the constant's contents as children.
	if (IsBindableA<FBindableStruct>() && HasValidBindableStructType())
	{
		const TSharedRef<FInstancedStructProvider> StructProvider = MakeShared<FInstancedStructProvider>(ConstantValueHandle);
		const TAttribute<bool> IsConstantEnabled = TAttribute<bool>::CreateLambda([Handle = PropertyHandle]()
			{
				return !FirstBindableHasBinding(Handle);
			});

		
		bool bCustomizedProperty = false;
		if (const UStruct* BaseStruct = StructProvider->GetBaseStructure())
		{
			const FPropertyEditorModule* PropertyEditorModule = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor");
			bCustomizedProperty = PropertyEditorModule && PropertyEditorModule->IsCustomizedStruct(BaseStruct, FCustomPropertyTypeLayoutMap());
			
			if (bCustomizedProperty)
			{
				const FText Label = BaseStruct->GetDisplayNameText();
				const FName PropertyName = ConstantValueHandle->GetProperty()->GetFName();
		
				// A constant type with its own registered IPropertyTypeCustomization has to go through ChildBuilder.AddChildStructure to retain their own customizations.
				IDetailPropertyRow* StructRow = ChildBuilder.AddChildStructure(
					ConstantValueHandle.ToSharedRef(),
					StructProvider,
					PropertyName,
					Label);

				if (StructRow != nullptr)
				{
					StructRow->IsEnabled(IsConstantEnabled);
				}
			}
		}
		
		if (!bCustomizedProperty)
		{
			ConstantValueHandle->RemoveChildren();
			TArray<TSharedPtr<IPropertyHandle>> ChildProperties = ConstantValueHandle->AddChildStructure(StructProvider);
			for (const TSharedPtr<IPropertyHandle>& ChildHandle : ChildProperties)
			{
				if (ChildHandle.IsValid())
				{
					ChildBuilder.AddProperty(ChildHandle.ToSharedRef())
						.IsEnabled(IsConstantEnabled);
				}
			}
		}
	}
	// Explicitly expand FTransform sub-properties to ensure their customizations are picked up
	else if (IsBindableA<FBindableTransform>())
	{
		uint32 NumChildren = 0;
		ConstantValueHandle->GetNumChildren(NumChildren);
		for (uint32 ChildIndex = 0; ChildIndex < NumChildren; ++ChildIndex)
		{
			TSharedPtr<IPropertyHandle> ChildHandle = ConstantValueHandle->GetChildHandle(ChildIndex);
			if (ChildHandle.IsValid())
			{
				ChildBuilder.AddProperty(ChildHandle.ToSharedRef())
					.IsEnabled(TAttribute<bool>::CreateLambda([Handle = PropertyHandle]() { return !FirstBindableHasBinding(Handle); }));
			}
		}
	}
	// FBindableContainer: the constant bag's single value property, edited with the element type's own editors
	// (array rows, struct members, class-restricted object pickers).
	else if (IsBindableA<FBindableContainer>())
	{
		FPropertyBagInstanceDataDetails::FConstructParams Params;
		Params.BagStructProperty = ConstantValueHandle;
		Params.PropUtils = PropertyUtilities;
		Params.ChildRowFeatures = EPropertyBagChildRowFeatures::Fixed;
		ChildBuilder.AddCustomBuilder(MakeShared<FBindableContainerValueDetails>(Params,
			TAttribute<bool>::CreateLambda([Handle = PropertyHandle]()
			{
				return !FirstBindableHasBinding(Handle);
			})));
	}

	// All other types: intentionally empty -- suppresses ConstantValue and Binding as separate child rows.
}

} // namespace UE::UAF::Editor

#undef LOCTEXT_NAMESPACE
