// Copyright Epic Games, Inc. All Rights Reserved.

#include "BindableValue/UAFBindableValueCustomization.h"

#include "DetailWidgetRow.h"
#include "PropertyHandle.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/UIAction.h"
#include "Styling/AppStyle.h"
#include "Textures/SlateIcon.h"
#include "StructUtils/PropertyBag.h"
#include "UObject/UnrealType.h"
#include "IPropertyUtilities.h"

#include "AnimNextRigVMAsset.h"
#include "Variables/SVariablePickerCombo.h"
#include "Variables/VariablePickerArgs.h"
#include "Variables/AnimNextVariableReference.h"
#include "Variables/AnimNextSoftVariableReference.h"
#include "Param/ParamType.h"

#include "BindableValue/UAFBindableTypes.h"
#include "BindableValue/UAFPropertyBinding.h"
#include "SEnumCombo.h"
#include "IDetailChildrenBuilder.h"
#include "InstancedStructDetails.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "PropertyCustomizationHelpers.h"

#define LOCTEXT_NAMESPACE "UAFBindableValueCustomization"

namespace
{

/**
 * Returns the FAnimNextParamType that corresponds to the concrete FBindableXxx subtype.
 * For FBindableEnum, reads EnumClass from the first raw data element of InPropertyHandle.
 */
FAnimNextParamType GetBindableParamType(const UScriptStruct* BindableStruct, TSharedPtr<IPropertyHandle> InPropertyHandle)
{
	using EValueType     = EPropertyBagPropertyType;
	using EContainerType = EPropertyBagContainerType;

	if (!BindableStruct)
	{
		return FAnimNextParamType();
	}

	if (BindableStruct == FBindableBool::StaticStruct())
	{
		return FAnimNextParamType(EValueType::Bool);
	}
	if (BindableStruct == FBindableFloat::StaticStruct())
	{
		return FAnimNextParamType(EValueType::Float);
	}
	if (BindableStruct == FBindableDouble::StaticStruct())
	{
		return FAnimNextParamType(EValueType::Double);
	}
	if (BindableStruct == FBindableInt32::StaticStruct())
	{
		return FAnimNextParamType(EValueType::Int32);
	}
	if (BindableStruct == FBindableInt64::StaticStruct())
	{
		return FAnimNextParamType(EValueType::Int64);
	}
	if (BindableStruct == FBindableByte::StaticStruct())
	{
		return FAnimNextParamType(EValueType::Byte);
	}
	if (BindableStruct == FBindableName::StaticStruct())
	{
		return FAnimNextParamType(EValueType::Name);
	}
	if (BindableStruct == FBindableVector::StaticStruct())
	{
		return FAnimNextParamType(EValueType::Struct, EContainerType::None, TBaseStructure<FVector>::Get());
	}
	if (BindableStruct == FBindableQuat::StaticStruct())
	{
		return FAnimNextParamType(EValueType::Struct, EContainerType::None, TBaseStructure<FQuat>::Get());
	}
	if (BindableStruct == FBindableTransform::StaticStruct())
	{
		return FAnimNextParamType(EValueType::Struct, EContainerType::None, TBaseStructure<FTransform>::Get());
	}

	if (BindableStruct == FBindableEnum::StaticStruct())
	{
		UEnum* EnumClass = nullptr;
		if (InPropertyHandle.IsValid())
		{
			InPropertyHandle->EnumerateRawData(
				[&EnumClass](void* RawData, const int32, const int32) -> bool
				{
					const FBindableEnum* Bindable = static_cast<const FBindableEnum*>(RawData);
					EnumClass = Bindable->GetEnumClass();
					return false; // first instance only
				});
		}
		if (EnumClass)
		{
			return FAnimNextParamType(EValueType::Enum, EContainerType::None, EnumClass);
		}
		return FAnimNextParamType();
	}

	if (BindableStruct == FBindableStruct::StaticStruct())
	{
		UScriptStruct* InnerStruct = nullptr;
		if (InPropertyHandle.IsValid())
		{
			InPropertyHandle->EnumerateRawData(
				[&InnerStruct](void* RawData, const int32, const int32) -> bool
				{
					const FBindableStruct* Bindable = static_cast<const FBindableStruct*>(RawData);
					// Prefer StructClass (explicit type restriction) over ConstantValue's runtime type
					if (Bindable->GetStructClass())
					{
						InnerStruct = Bindable->GetStructClass();
					}
					else
					{
						InnerStruct = const_cast<UScriptStruct*>(Bindable->GetConstantValue().GetScriptStruct());
					}
					return false;
				});
		}
		if (InnerStruct)
		{
			return FAnimNextParamType(EValueType::Struct, EContainerType::None, InnerStruct);
		}
		return FAnimNextParamType();
	}

	if (BindableStruct == FBindableObject::StaticStruct())
	{
		UClass* ObjClass = nullptr;
		if (InPropertyHandle.IsValid())
		{
			InPropertyHandle->EnumerateRawData(
				[&ObjClass](void* RawData, const int32, const int32) -> bool
				{
					ObjClass = static_cast<const FBindableObject*>(RawData)->GetObjectClass();
					return false;
				});
		}
		return FAnimNextParamType(EValueType::Object, EContainerType::None,
			ObjClass ? ObjClass : UObject::StaticClass());
	}

	return FAnimNextParamType();
}

} // anonymous namespace

namespace UE::UAF::Editor
{

void FBindableValueCustomization::CustomizeHeader(
	TSharedRef<IPropertyHandle>      InPropertyHandle,
	FDetailWidgetRow&                InHeaderRow,
	IPropertyTypeCustomizationUtils& InCustomizationUtils)
{
	PropertyHandle = InPropertyHandle;

	const FProperty*       Property    = PropertyHandle->GetProperty();
	const FStructProperty* StructProp  = CastField<FStructProperty>(Property);
	if (!StructProp)
	{
		return;
	}

	const UScriptStruct* BindableStruct = StructProp->Struct;

	// For FBindableStruct: read StructClass and auto-initialize ConstantValue via the property system.
	// We must NOT modify raw data directly — use copy+export+SetValueFromFormattedString so that
	// undo, dirty marking, and OnPropertyChanged callbacks all fire correctly.
	if (BindableStruct == FBindableStruct::StaticStruct())
	{
		bIsBindableStruct = true;
		bool bNeedsInitialization = false;
		PropertyHandle->EnumerateConstRawData(
			[this, &bNeedsInitialization](const void* RawData, const int32, const int32) -> bool
			{
				const FBindableStruct* Bindable = static_cast<const FBindableStruct*>(RawData);
				if (Bindable->GetStructClass())
				{
					ResolvedStructClass = Bindable->GetStructClass();
					const FInstancedStruct& Current = Bindable->GetConstantValue();
					if (!Current.IsValid() || Current.GetScriptStruct() != Bindable->GetStructClass())
					{
						bNeedsInitialization = true;
					}
				}
				return false;
			});

		if (bNeedsInitialization)
		{
			FString TextValue;
			PropertyHandle->EnumerateConstRawData(
				[&TextValue, BindableStruct, ResolvedClass = ResolvedStructClass](const void* RawData, const int32, const int32) -> bool
				{
					const int32 StructSize = BindableStruct->GetStructureSize();

					TArray<uint8> CopyBuf;
					CopyBuf.SetNumUninitialized(StructSize);
					BindableStruct->InitializeStruct(CopyBuf.GetData());
					BindableStruct->CopyScriptStruct(CopyBuf.GetData(), RawData);

					FInstancedStruct NewValue;
					NewValue.InitializeAs(ResolvedClass);
					static_cast<FBindableStruct*>(static_cast<void*>(CopyBuf.GetData()))->SetConstantValue(MoveTemp(NewValue));

					TArray<uint8> DefaultBuf;
					DefaultBuf.SetNumUninitialized(StructSize);
					BindableStruct->InitializeStruct(DefaultBuf.GetData());

					BindableStruct->ExportText(TextValue, CopyBuf.GetData(), DefaultBuf.GetData(), nullptr, 0, nullptr, true);

					BindableStruct->DestroyStruct(DefaultBuf.GetData());
					BindableStruct->DestroyStruct(CopyBuf.GetData());
					return false;
				});

			PropertyHandle->SetValueFromFormattedString(TextValue);
		}
	}

	const FAnimNextParamType TargetParamType = GetBindableParamType(BindableStruct, PropertyHandle);

	// -----------------------------------------------------------------------
	// Shared helpers (captured by value into lambdas below)
	// -----------------------------------------------------------------------

	// Returns true if the first element has an active binding.
	auto HasBinding = [Handle = PropertyHandle]() -> bool
	{
		bool bResult = false;
		Handle->EnumerateConstRawData([&bResult](const void* RawData, const int32, const int32) -> bool
		{
			bResult = static_cast<const FBindableValueBase*>(RawData)->HasBinding();
			return false; // first only
		});
		return bResult;
	};

	// Clears the binding via copy + export + SetValueFromFormattedString.
	// We must NOT modify raw data before SetValueFromFormattedString, because the property
	// system compares the new text against the current in-memory state. If they match (because
	// we already mutated raw data), no change is detected and the pin default is never updated.
	auto ClearBinding = [Handle = PropertyHandle]()
	{
		const FStructProperty* StructProp = CastField<FStructProperty>(Handle->GetProperty());
		if (!StructProp)
		{
			return;
		}

		FString TextValue;
		Handle->EnumerateConstRawData(
			[&TextValue, StructProp](const void* RawData, const int32, const int32) -> bool
			{
				UScriptStruct* Struct = StructProp->Struct;
				const int32 StructSize = Struct->GetStructureSize();

				TArray<uint8> CopyBuf;
				CopyBuf.SetNumUninitialized(StructSize);
				Struct->InitializeStruct(CopyBuf.GetData());
				Struct->CopyScriptStruct(CopyBuf.GetData(), RawData);
				static_cast<FBindableValueBase*>(static_cast<void*>(CopyBuf.GetData()))->ClearBinding();

				TArray<uint8> DefaultBuf;
				DefaultBuf.SetNumUninitialized(StructSize);
				Struct->InitializeStruct(DefaultBuf.GetData());

				Struct->ExportText(TextValue, CopyBuf.GetData(), DefaultBuf.GetData(), nullptr, 0, nullptr, true);

				Struct->DestroyStruct(DefaultBuf.GetData());
				Struct->DestroyStruct(CopyBuf.GetData());
				return false;
			});

		Handle->SetValueFromFormattedString(TextValue);
	};

	// -----------------------------------------------------------------------
	// Collect filter assets from selected objects (context sensitivity)
	// -----------------------------------------------------------------------

	{
		TArray<TWeakObjectPtr<UObject>> Objects = InCustomizationUtils.GetPropertyUtilities()->GetSelectedObjects();
		for (const TWeakObjectPtr<UObject>& WeakObject : Objects)
		{
			UObject* Object = WeakObject.Get();
			if (!Object)
			{
				continue;
			}

			if (const UUAFRigVMAsset* Asset = Cast<UUAFRigVMAsset>(Object))
			{
				FilterAssets.AddUnique(Asset);
			}
			if (const UUAFRigVMAsset* OuterAsset = Object->GetTypedOuter<UUAFRigVMAsset>())
			{
				FilterAssets.AddUnique(OuterAsset);
			}
		}

		TArray<TWeakObjectPtr<const UUAFRigVMAsset>> ReferencedAssets;
		for (const TWeakObjectPtr<const UUAFRigVMAsset>& WeakAsset : FilterAssets)
		{
			if (const UUAFRigVMAsset* Asset = WeakAsset.Get())
			{
				for (const UUAFRigVMAsset* Referenced : Asset->GetReferencedVariableAssets())
				{
					ReferencedAssets.Add(Referenced);
				}
			}
		}
		FilterAssets.Append(ReferencedAssets);
	}

	// -----------------------------------------------------------------------
	// Build FVariablePickerArgs
	// -----------------------------------------------------------------------

	FVariablePickerArgs PickerArgs;

	if (TargetParamType.IsValid())
	{
		PickerArgs.CompatibleTypes = { TargetParamType };
	}

	// Helper: sets a binding by exporting from a copy and calling SetValueFromFormattedString.
	// We must NOT modify the property handle's raw data before SetValueFromFormattedString,
	// because the property system compares the new text against the current in-memory state.
	// If they match (because we already mutated raw data), no change is detected and the
	// AnimNext editor's UpdatePinDefaultValue callback never fires.
	auto SetBindingViaText = [](TSharedPtr<IPropertyHandle> Handle, const FUAFPropertyBinding& InBinding)
	{
		const FStructProperty* StructProp = CastField<FStructProperty>(Handle->GetProperty());
		if (!StructProp)
		{
			return;
		}

		FString TextValue;
		Handle->EnumerateConstRawData(
			[&TextValue, &InBinding, StructProp](const void* RawData, const int32, const int32) -> bool
			{
				UScriptStruct* Struct = StructProp->Struct;
				const int32 StructSize = Struct->GetStructureSize();

				// Make a copy of the current value and set the binding on the copy
				TArray<uint8> CopyBuf;
				CopyBuf.SetNumUninitialized(StructSize);
				Struct->InitializeStruct(CopyBuf.GetData());
				Struct->CopyScriptStruct(CopyBuf.GetData(), RawData);
				static_cast<FBindableValueBase*>(static_cast<void*>(CopyBuf.GetData()))->SetBinding(InBinding);

				// Export text from the copy (property handle data is untouched)
				TArray<uint8> DefaultBuf;
				DefaultBuf.SetNumUninitialized(StructSize);
				Struct->InitializeStruct(DefaultBuf.GetData());

				Struct->ExportText(TextValue, CopyBuf.GetData(), DefaultBuf.GetData(), nullptr, 0, nullptr, /*bAllowNativeOverride=*/true);

				Struct->DestroyStruct(DefaultBuf.GetData());
				Struct->DestroyStruct(CopyBuf.GetData());
				return false; // first instance only
			});

		// Text differs from current state → property system detects the change → fires notification
		Handle->SetValueFromFormattedString(TextValue);
	};

	// Write a Variable binding.
	PickerArgs.OnVariablePicked = FOnVariablePicked::CreateLambda(
		[this, SetBindingViaText](const FAnimNextSoftVariableReference& SoftRef, const FAnimNextParamType& /*Type*/)
		{
			FUAFPropertyBinding NewBinding;
			NewBinding.SourceType     = EUAFBindingSourceType::Variable;
			NewBinding.SourceVariable = FAnimNextVariableReference(SoftRef);
			SetBindingViaText(PropertyHandle, NewBinding);
		});

	// Write a SubProperty binding.
	PickerArgs.OnSubPropertyVariablePicked = FOnSubPropertyVariablePicked::CreateLambda(
		[this, SetBindingViaText](
			const FAnimNextSoftVariableReference& TopVarRef,
			const TArray<FName>&                  SubPropertyPath,
			const FAnimNextParamType& /*LeafType*/)
		{
			FUAFPropertyBinding NewBinding;
			NewBinding.SourceType     = EUAFBindingSourceType::SubProperty;
			NewBinding.SourceVariable = FAnimNextVariableReference(TopVarRef);
			for (const FName& Seg : SubPropertyPath)
			{
				NewBinding.SubPropertyPath.AddPathSegment(Seg);
			}
			SetBindingViaText(PropertyHandle, NewBinding);

			FSlateApplication::Get().DismissAllMenus();
		});

	// -----------------------------------------------------------------------
	// Context sensitivity
	// -----------------------------------------------------------------------

	if (FilterAssets.Num() > 0)
	{
		OnIsContextSensitiveDelegate = FOnIsContextSensitive::CreateLambda([this]() -> bool
		{
			return bIsContextSensitive;
		});

		PickerArgs.OnIsContextSensitive = &OnIsContextSensitiveDelegate;

		PickerArgs.OnContextSensitivityChanged = FOnContextSensitivityChanged::CreateLambda(
			[this](bool bInIsContextSensitive)
			{
				bIsContextSensitive = bInIsContextSensitive;
			});

		PickerArgs.OnGetIncludeExcludeFilter = FOnGetIncludeExcludeFilter::CreateLambda(
			[this](EAnimNextExportedVariableFlags& OutFlagInclusionFilter, EAnimNextExportedVariableFlags& OutFlagExclusionFilter)
			{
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

		PickerArgs.OnFilterVariable = FOnFilterVariable::CreateLambda(
			[this](const FAnimNextSoftVariableReference& InVariableReference) -> EFilterVariableResult
			{
				if (!bIsContextSensitive || FilterAssets.Num() == 0)
				{
					return EFilterVariableResult::Include;
				}
				for (const TWeakObjectPtr<const UUAFRigVMAsset>& WeakFilterAsset : FilterAssets)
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

	// -----------------------------------------------------------------------
	// Build row: [ConstantValue (greyed when bound)] [SVariablePickerCombo] [×]
	// -----------------------------------------------------------------------

	ConstantValueHandle = PropertyHandle->GetChildHandle(FName("ConstantValue"));

	TSharedRef<SWidget> ConstantWidget = SNullWidget::NullWidget;
	if (ConstantValueHandle.IsValid())
	{
		UEnum* EnumClass = nullptr;
		if (BindableStruct == FBindableEnum::StaticStruct())
		{
			PropertyHandle->EnumerateRawData([&EnumClass](void* RawData, const int32, const int32) -> bool
			{
				EnumClass = static_cast<const FBindableEnum*>(RawData)->GetEnumClass();
				return false;
			});
		}

		if (EnumClass)
		{
			ConstantWidget = SNew(SEnumComboBox, EnumClass)
				.CurrentValue_Lambda([Handle = ConstantValueHandle]() -> int32
				{
					int32 Value = 0;
					Handle->GetValue(Value);
					return Value;
				})
				.OnEnumSelectionChanged_Lambda([Handle = PropertyHandle, StructType = BindableStruct](int32 NewValue, ESelectInfo::Type)
				{
					// Use copy+export+SetValueFromFormattedString on the parent handle so
					// the value change and pin default text update happen atomically.
					// Direct SetValue on the child handle gets overwritten by the workspace
					// re-importing the old pin default text during the change notification.
					FString TextValue;
					Handle->EnumerateConstRawData(
						[&TextValue, NewValue, StructType](const void* RawData, const int32, const int32) -> bool
						{
							const int32 StructSize = StructType->GetStructureSize();

							TArray<uint8> CopyBuf;
							CopyBuf.SetNumUninitialized(StructSize);
							StructType->InitializeStruct(CopyBuf.GetData());
							StructType->CopyScriptStruct(CopyBuf.GetData(), RawData);
							static_cast<FBindableEnum*>(static_cast<void*>(CopyBuf.GetData()))->SetConstantValue(NewValue);

							StructType->ExportText(TextValue, CopyBuf.GetData(), CopyBuf.GetData(), nullptr, 0, nullptr, /*bAllowNativeOverride=*/true);

							StructType->DestroyStruct(CopyBuf.GetData());
							return false;
						});

					Handle->SetValueFromFormattedString(TextValue);
				});
		}
		else if (bIsBindableStruct && ResolvedStructClass)
		{
			// FBindableStruct with known type: show type name label; child properties exposed in CustomizeChildren
			ConstantWidget = SNew(STextBlock)
				.Text(ResolvedStructClass->GetDisplayNameText());
		}
		else if (BindableStruct == FBindableObject::StaticStruct())
		{
			UClass* ObjClass = nullptr;
			PropertyHandle->EnumerateRawData([&ObjClass](void* RawData, const int32, const int32) -> bool
			{
				ObjClass = static_cast<const FBindableObject*>(RawData)->GetObjectClass();
				return false;
			});

			ConstantWidget = SNew(SObjectPropertyEntryBox)
				.PropertyHandle(ConstantValueHandle)
				.AllowedClass(ObjClass ? ObjClass : UObject::StaticClass());
		}
		else
		{
			ConstantWidget = ConstantValueHandle->CreatePropertyValueWidgetWithCustomization(nullptr);
		}
	}

	InHeaderRow
	.NameContent()
	[
		PropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	.MinDesiredWidth(250.f)
	[
		SNew(SHorizontalBox)

		// Constant value editor — greyed out when a binding is active.
		+ SHorizontalBox::Slot()
		.FillWidth(1.f)
		.VAlign(VAlign_Center)
		[
			SNew(SBox)
			.IsEnabled_Lambda([HasBinding]() -> bool
			{
				return !HasBinding();
			})
			[
				ConstantWidget
			]
		]

		// Variable picker combo.
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(4.f, 0.f, 0.f, 0.f)
		[
			SNew(SVariablePickerCombo)
			.PickerArgs(PickerArgs)
			.OnGetVariableReference_Lambda([this]() -> FAnimNextSoftVariableReference
			{
				FAnimNextSoftVariableReference Result;
				PropertyHandle->EnumerateConstRawData(
					[&Result](const void* RawData, const int32, const int32) -> bool
					{
						const FBindableValueBase* Base = static_cast<const FBindableValueBase*>(RawData);
						if (const FUAFPropertyBinding* Binding = Base->GetBinding())
						{
							Result = FAnimNextSoftVariableReference(Binding->SourceVariable);
						}
						return false; // first instance only
					});
				return Result;
			})
			.OnGetVariableType_Lambda([TargetParamType]() -> FAnimNextParamType
			{
				return TargetParamType;
			})
			// Show the full path (e.g. "TestVector.X") for sub-property bindings.
			.VariableName_Lambda([Handle = PropertyHandle]() -> FText
			{
				FText Result;
				Handle->EnumerateConstRawData(
					[&Result](const void* RawData, const int32, const int32) -> bool
					{
						const FBindableValueBase* Base = static_cast<const FBindableValueBase*>(RawData);
						if (const FUAFPropertyBinding* B = Base->GetBinding())
						{
							FString DisplayName = B->SourceVariable.GetName().ToString();
							if (B->SourceType == EUAFBindingSourceType::SubProperty
								&& B->SubPropertyPath.NumSegments() > 0)
							{
								DisplayName += TEXT(".") + B->SubPropertyPath.ToString();
							}
							Result = FText::FromString(DisplayName);
						}
						return false; // first instance only
					});
				return Result;
			})
		]

		// Clear button — only visible when a binding is active.
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(2.f, 0.f, 0.f, 0.f)
		[
			SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "SimpleButton")
			.ToolTipText(LOCTEXT("ClearBindingTooltip", "Clear Binding"))
			.Visibility_Lambda([HasBinding]() -> EVisibility
			{
				return HasBinding() ? EVisibility::Visible : EVisibility::Collapsed;
			})
			.OnClicked_Lambda([ClearBinding]() -> FReply
			{
				ClearBinding();
				return FReply::Handled();
			})
			[
				SNew(SImage)
				.Image(FAppStyle::GetBrush("Icons.X"))
				.ColorAndOpacity(FSlateColor::UseForeground())
			]
		]
	];

	// Right-click "Clear Binding" context menu action on the detail row.
	InHeaderRow.AddCustomContextMenuAction(
		FUIAction(
			FExecuteAction::CreateLambda([ClearBinding]() { ClearBinding(); }),
			FCanExecuteAction::CreateLambda([HasBinding]() { return HasBinding(); })),
		LOCTEXT("ClearBindingAction",        "Clear Binding"),
		LOCTEXT("ClearBindingActionTooltip", "Remove the variable binding from this property"),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.X"));
}

void FBindableValueCustomization::CustomizeChildren(
	TSharedRef<IPropertyHandle>      InPropertyHandle,
	IDetailChildrenBuilder&          ChildBuilder,
	IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	// For FBindableStruct with a known StructClass, expose the inner struct fields directly as children.
	if (bIsBindableStruct && ResolvedStructClass && ConstantValueHandle.IsValid())
	{
		// Lambda to check if binding is active (greyed out when bound).
		auto HasBinding = [Handle = PropertyHandle]() -> bool
		{
			bool bResult = false;
			Handle->EnumerateConstRawData([&bResult](const void* RawData, const int32, const int32) -> bool
			{
				bResult = static_cast<const FBindableValueBase*>(RawData)->HasBinding();
				return false;
			});
			return bResult;
		};

		TSharedRef<FInstancedStructProvider> StructProvider =
			MakeShared<FInstancedStructProvider>(ConstantValueHandle);
		ConstantValueHandle->RemoveChildren();
		TArray<TSharedPtr<IPropertyHandle>> ChildProperties = ConstantValueHandle->AddChildStructure(StructProvider);
		for (const TSharedPtr<IPropertyHandle>& ChildHandle : ChildProperties)
		{
			if (ChildHandle.IsValid())
			{
				ChildBuilder.AddProperty(ChildHandle.ToSharedRef())
					.IsEnabled(TAttribute<bool>::CreateLambda([HasBinding]() { return !HasBinding(); }));
			}
		}
	}
	// All other types: intentionally empty — suppresses ConstantValue and Binding as separate child rows.
}

} // namespace UE::UAF::Editor

#undef LOCTEXT_NAMESPACE
