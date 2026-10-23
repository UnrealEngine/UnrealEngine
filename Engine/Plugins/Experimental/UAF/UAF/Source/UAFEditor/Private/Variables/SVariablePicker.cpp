// Copyright Epic Games, Inc. All Rights Reserved.

#include "SVariablePicker.h"

#include "EditorUtils.h"
#include "Engine/Blueprint.h"
#include "HAL/IConsoleManager.h"
#include "IAnimNextUncookedOnlyModule.h"
#include "UncookedOnlyUtils.h"
#include "UAFAssetRegistryDataVersion.h"
#include "Param/ParamType.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Images/SImage.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/PropertyViewer/SPropertyViewer.h"
#include "Variables/AnimNextSoftVariableReference.h"
#include "Widgets/Input/SCheckBox.h"
#include "Settings/UAFEditorUserSettings.h"
#include "StructUtils/InstancedStruct.h"

#define LOCTEXT_NAMESPACE "SVariablePicker"

namespace UE::UAF::Editor
{

void SVariablePicker::Construct(const FArguments& InArgs)
{
	Args = InArgs._Args;

	FieldIterator = MakeUnique<FFieldIterator>();
	FieldIterator->Outer = this;
	FieldIterator->CompatibleTypes = Args.CompatibleTypes;
	const bool bAutoExpand = Args.CompatibleTypes.Num() > 0;
	FieldIterator->bAllowStructExpansion = Args.bAllowStructExpansion || bAutoExpand;
	FieldExpander.bAllowStructExpansion  = Args.bAllowStructExpansion || bAutoExpand;
	FieldExpander.bIsOutputBinding = Args.bIsOutputBinding;

	// Only request the post-slot when GUIDs are actually shown — no need for a trailing GUID widget otherwise.
	const bool bShowBindingGuids = GetDefault<UUAFEditorUserSettings>()->bShowBindingGuids;

	ChildSlot
	[
		SNew(SBox)
		.WidthOverride(400.0f)
		.HeightOverride(400.0f)
		.Padding(2.0f)
		[
			SNew(SVerticalBox)
			+SVerticalBox::Slot()
			.FillHeight(1.0f)
			[
				SAssignNew(PropertyViewer, UE::PropertyViewer::SPropertyViewer)
				.OnSelectionChanged(this, &SVariablePicker::HandleFieldPicked)
				.OnGenerateContainer(this, &SVariablePicker::HandleGenerateContainer)
				.OnGetPostSlot(bShowBindingGuids ? UE::PropertyViewer::SPropertyViewer::FGetFieldWidget::CreateSP(this, &SVariablePicker::HandleGenerateFieldPostSlot) : UE::PropertyViewer::SPropertyViewer::FGetFieldWidget())
				.FieldIterator(FieldIterator.Get())
				.FieldExpander(&FieldExpander)
				.OverrideIconColorSettings(FUtils::GetPinTypeFieldColorSettings())
				.bShowSearchBox(true)
				.bSanitizeName(true)
				.bFocusSearchBox(Args.bFocusSearchWidget)
			]
			+SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0, 2.0f, 0.0f, 0.0f)
			[
				SNew(SCheckBox)
				.ToolTipText(LOCTEXT("ContextSensitiveTooltip", "Whether to only display variables that are valid in the current context"))
				.Visibility_Lambda([this]()
				{
					return Args.OnIsContextSensitive.IsBound() ? EVisibility::Visible : EVisibility::Collapsed;
				})
				.IsChecked_Lambda([this]()
				{
					if (Args.OnIsContextSensitive.IsBound())
					{
						return Args.OnIsContextSensitive.Execute() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
					}
					return ECheckBoxState::Undetermined;
				})
				.OnCheckStateChanged_Lambda([this](ECheckBoxState InState)
				{
					Args.OnContextSensitivityChanged.ExecuteIfBound(InState == ECheckBoxState::Checked);
					RefreshEntries();
				})
				.Content()
				[
					SNew(STextBlock)
					.Text(LOCTEXT("ContextSensitive", "Context Sensitive"))
				]
			]
		]
	];

	RefreshEntries();
}

void SVariablePicker::RefreshEntries()
{
	PropertyViewer->RemoveAll();
	CachedContainers.Reset();
	ContainerMap.Reset();

	EAnimNextExportedVariableFlags FlagInclusionFilter = Args.FlagInclusionFilter;
	EAnimNextExportedVariableFlags FlagExclusionFilter = Args.FlagExclusionFilter;
	Args.OnGetIncludeExcludeFilter.ExecuteIfBound(FlagInclusionFilter, FlagExclusionFilter);

	const bool bRequiresOutputFlags = EnumHasAnyFlags(FlagInclusionFilter, EAnimNextExportedVariableFlags::Output) || Args.RequiresOutputFlags();
	const bool bRequiresScopeFlags = bRequiresOutputFlags
		|| EnumHasAnyFlags(FlagInclusionFilter | FlagExclusionFilter, EAnimNextExportedVariableFlags::Input)
		|| Args.RequiresScopeFlags();
	const UncookedOnly::FUAFAssetRegistryDataVersion::Type RequiredScopeVersion = bRequiresOutputFlags
		? UncookedOnly::FUAFAssetRegistryDataVersion::VariableDeclarationExportsIncludeOutput
		: UncookedOnly::FUAFAssetRegistryDataVersion::VariableDeclarationExportsIncludeScope;

	// Add variables exposed on assets
	TMap<FAssetData, FAnimNextAssetRegistryExports> Exports;
	if(UncookedOnly::FUtils::GetExportsOfTypeFromAssetRegistry<FAnimNextVariableDeclarationData>(Exports))
	{
		for(TPair<FAssetData, FAnimNextAssetRegistryExports>& ExportPair : Exports)
		{
			if (bRequiresScopeFlags && UncookedOnly::FUtils::GetAssetRegistryDataVersion(ExportPair.Key) < RequiredScopeVersion)
			{
				FAnimNextAssetRegistryExports VersionedExports;
				if (UncookedOnly::FUtils::GetAssetExportsAtVersion(ExportPair.Key, RequiredScopeVersion, /*bLoadIfStale=*/ false, VersionedExports))
				{
					ExportPair.Value = MoveTemp(VersionedExports);
				}
			}

			if(ExportPair.Value.Exports.Num() > 0)
			{
				// Add a placeholder struct for this asset's properties
				TArray<FPropertyBagPropertyDesc> PropertyDescs;
				PropertyDescs.Reserve(ExportPair.Value.Exports.Num());
				for(const FAnimNextExport& Export : ExportPair.Value.Exports)
				{
					if (const FAnimNextVariableDeclarationData* VariableEntry = Export.Data.GetPtr<FAnimNextVariableDeclarationData>())
					{
						if (!Args.IsScopeAllowed(static_cast<EAnimNextExportedVariableFlags>(VariableEntry->Flags)))
						{
							continue;
						}

						const bool bHasInclusionFlags = EnumHasAllFlags(static_cast<EAnimNextExportedVariableFlags>(VariableEntry->Flags), FlagInclusionFilter);
						const bool bHasExclusionFlags = EnumHasAnyFlags(static_cast<EAnimNextExportedVariableFlags>(VariableEntry->Flags), FlagExclusionFilter);
						
						if(bHasInclusionFlags && !bHasExclusionFlags && Export.Identifier != NAME_None && VariableEntry->Type.IsValid())
						{
							const FAnimNextSoftVariableReference VariableReference = FAnimNextSoftVariableReference::FromName(Export.Identifier, ExportPair.Key.ToSoftObjectPath());
							if (!Args.OnFilterVariable.IsBound() || Args.OnFilterVariable.Execute(VariableReference) == EFilterVariableResult::Include)
							{
								bool bPassesTypeFilter = IsPickableType(VariableEntry->Type);

								if (!bPassesTypeFilter && FieldIterator->bAllowStructExpansion &&
									VariableEntry->Type.GetValueType() == EPropertyBagPropertyType::Struct)
								{
									if (const UScriptStruct* ScriptStruct = Cast<UScriptStruct>(VariableEntry->Type.GetValueTypeObject()))
									{
										// Without sub-property picking the struct row itself must still pass the type filter.
										const bool bStructPassesFilter = Args.OnSubPropertyVariablePicked.IsBound() 
											|| !Args.OnFilterVariableType.IsBound()
											|| Args.OnFilterVariableType.Execute(VariableEntry->Type) == EFilterVariableResult::Include;
										bPassesTypeFilter = bStructPassesFilter && HasPickableStructMember(ScriptStruct);
									}
								}

								if (bPassesTypeFilter)
								{
									FPropertyBagPropertyDesc& Desc = PropertyDescs.Emplace_GetRef(Export.Identifier, VariableEntry->Type.GetContainerType(), VariableEntry->Type.GetValueType(), VariableEntry->Type.GetValueTypeObject());
								}
							}
						}
					}
				}

				if(PropertyDescs.Num() > 0)
				{
					const FText DisplayName = FText::FromName(ExportPair.Key.AssetName);
					const FText TooltipText = FText::FromString(ExportPair.Key.GetObjectPathString());
					FContainerInfo& ContainerInfo = CachedContainers.Emplace_GetRef(DisplayName, TooltipText, ExportPair.Key, MakeUnique<FInstancedPropertyBag>());
					ContainerInfo.PropertyBag->AddProperties(PropertyDescs);
					UE::PropertyViewer::SPropertyViewer::FHandle Handle = PropertyViewer->AddContainer(ContainerInfo.PropertyBag.Get()->GetPropertyBagStruct(), DisplayName);
					ContainerMap.Add(Handle, CachedContainers.Num() - 1);
				}
			}
		}
	}

}

bool SVariablePicker::GetFieldInfo(UE::PropertyViewer::SPropertyViewer::FHandle InHandle, const FFieldVariant& InField, FAnimNextSoftVariableReference& OutVariableReference, FAnimNextParamType& OutType) const
{
	if(const int32* ContainerIndexPtr = ContainerMap.Find(InHandle))
	{
		const FContainerInfo& ContainerInfo = CachedContainers[*ContainerIndexPtr];
		if(FProperty* Property = InField.Get<FProperty>())
		{
			FSoftObjectPath ObjectPath = ContainerInfo.AssetData.ToSoftObjectPath();
			UClass* AssetClass = ContainerInfo.AssetData.GetClass(EResolveClass::Yes);
			
			if (AssetClass != nullptr && AssetClass->IsChildOf(UBlueprint::StaticClass()))
			{
				// Shortcut to avoid loading asset
				// We know that the generated class of a blueprint will be appended with _C
				// We want the path to be to the runtime asset (i.e. the generated class) not the blueprint
				FString GeneratedClassName = ContainerInfo.AssetData.GetObjectPathString() + TEXT("_C");
				ObjectPath = GeneratedClassName;
			}

			OutVariableReference = FAnimNextSoftVariableReference::FromName(Property->GetFName(), ObjectPath);
			OutType = FAnimNextParamType::FromProperty(Property);

			return true;
		}
		
		OutVariableReference = FAnimNextSoftVariableReference();
		OutType = FAnimNextParamType();
	}

	return false;
}

void SVariablePicker::HandleFieldPicked(UE::PropertyViewer::SPropertyViewer::FHandle InHandle, TArrayView<const FFieldVariant> InFields, ESelectInfo::Type InSelectionType)
{
	if(InFields.Num() == 1)
	{
		FAnimNextParamType Type;
		FAnimNextSoftVariableReference SoftVariableReference;
		if(GetFieldInfo(InHandle, InFields.Last(), SoftVariableReference, Type))
		{
			if (!IsPickableType(Type))
			{
				return;  // not directly compatible — user must expand and pick a sub-property
			}

			const FAnimNextSoftVariableReference VariableReference = FAnimNextSoftVariableReference::FromName(SoftVariableReference.GetName(), SoftVariableReference.GetSoftObjectPath());
			if(ensure(Type.IsValid() && !VariableReference.IsNone()))
			{
				Args.OnVariablePicked.ExecuteIfBound(VariableReference, Type);
			}
		}
	}
	else if (InFields.Num() > 1 && Args.OnSubPropertyVariablePicked.IsBound())
	{
		// Sub-property path: InFields[0] = container variable, rest = path to leaf
		FAnimNextParamType TopType;
		FAnimNextSoftVariableReference TopVarRef;
		if (GetFieldInfo(InHandle, InFields[0], TopVarRef, TopType))
		{
			TArray<FName> PathNames;
			FAnimNextParamType LeafType;
			for (int32 i = 1; i < InFields.Num(); ++i)
			{
				if (FProperty* Prop = InFields[i].Get<FProperty>())
				{
					PathNames.Add(Prop->GetFName());
					LeafType = FAnimNextParamType::FromProperty(Prop);
				}
			}
			if (PathNames.Num() > 0 && LeafType.IsValid())
			{
				if (!IsPickableType(LeafType))
				{
					return;  // intermediate struct node — user must expand further
				}

				Args.OnSubPropertyVariablePicked.Execute(TopVarRef, PathNames, LeafType);
			}
		}
	}
}

TSharedRef<SWidget> SVariablePicker::HandleGenerateContainer(UE::PropertyViewer::SPropertyViewer::FHandle InHandle, TOptional<FText> InDisplayName)
{
	if(int32* ContainerIndexPtr = ContainerMap.Find(InHandle))
	{
		if(CachedContainers.IsValidIndex(*ContainerIndexPtr))
		{
			FContainerInfo& ContainerInfo = CachedContainers[*ContainerIndexPtr];

			return SNew(SHorizontalBox)
			+SHorizontalBox::Slot()
			.AutoWidth()
			.HAlign(HAlign_Right)
			.VAlign(VAlign_Center)
			[
				SNew(SImage)
				.Image(FAppStyle::GetBrush("ClassIcon.Object"))
			]
			+SHorizontalBox::Slot()
			.Padding(4.0f)
			[
				SNew(STextBlock)
				.Text(ContainerInfo.DisplayName)
				.ToolTipText(ContainerInfo.TooltipText)
			];
		}
	}

	return SNullWidget::NullWidget;
}

TSharedPtr<SWidget> SVariablePicker::HandleGenerateFieldPostSlot(UE::PropertyViewer::SPropertyViewer::FHandle InHandle, TArrayView<const FFieldVariant> InFields)
{
	if (!GetDefault<UUAFEditorUserSettings>()->bShowBindingGuids)
	{
		return nullptr;
	}

	// Only show GUIDs on top-level variable rows, not nested sub-property rows.
	if (InFields.Num() != 1)
	{
		return nullptr;
	}

	const int32* ContainerIndexPtr = ContainerMap.Find(InHandle);
	if (!ContainerIndexPtr || !CachedContainers.IsValidIndex(*ContainerIndexPtr))
	{
		return nullptr;
	}

	const FProperty* Property = InFields[0].Get<FProperty>();
	if (!Property)
	{
		return nullptr;
	}

	const FContainerInfo& ContainerInfo = CachedContainers[*ContainerIndexPtr];
	const UObject* Asset = ContainerInfo.AssetData.FastGetAsset();
	if (!Asset)
	{
		// Avoid forcing a load just to display a debug GUID.
		return nullptr;
	}

	const FGuid Guid = UncookedOnly::IAnimNextUncookedOnlyModule::Get().GetVariableGuidByName(Property->GetFName(), Asset);
	if (!Guid.IsValid())
	{
		return nullptr;
	}

	return SNew(STextBlock)
		.TextStyle(&FCoreStyle::Get().GetWidgetStyle<FTextBlockStyle>("SmallText"))
		.ColorAndOpacity(FLinearColor(0.6f, 0.6f, 0.6f))
		.Margin(FMargin(8.0f, 0.0f, 4.0f, 0.0f))
		.Text(FText::FromString(Guid.ToString()));
}

TArray<FFieldVariant> SVariablePicker::FFieldIterator::GetFields(const UStruct* Struct, const FName FieldName, const UStruct* ContainerStruct) const
{
	auto PassesFilterChecks = [this](const FProperty* InProperty) -> bool
	{
		if (!InProperty)
		{
			return false;
		}
		FAnimNextParamType Type = FAnimNextParamType::FromProperty(InProperty);
		return Type.IsValid() && Outer->IsPickableType(Type);
	};

	TArray<FFieldVariant> Result;
	for (TFieldIterator<FProperty> PropertyIt(Struct); PropertyIt; ++PropertyIt)
	{
		FProperty* Property = *PropertyIt;
		if (Outer->Args.bIsOutputBinding && Property->ArrayDim != 1)
		{
			continue;
		}
		if(PassesFilterChecks(Property))
		{
			Result.Add(FFieldVariant(Property));
		}
		else if (bAllowStructExpansion)
		{
			// Include struct-type properties that contain any compatible leaf at any depth (handles nested structs like FTransform -> FVector -> float)
			if (const FStructProperty* StructProp = CastField<FStructProperty>(Property))
			{
				if (Outer->HasPickableStructMember(StructProp->Struct))
				{
					Result.Add(FFieldVariant(Property));
				}
			}
		}
	}

	return Result;
}

TOptional<const UClass*> SVariablePicker::FFieldExpander::CanExpandObject(const FObjectPropertyBase* Property, const UObject* Instance) const
{
	return TOptional<const UClass*>();
}

bool SVariablePicker::FFieldExpander::CanExpandScriptStruct(const FStructProperty* StructProperty) const
{
	if (bIsOutputBinding && (StructProperty->ArrayDim != 1 || StructProperty->Struct == FInstancedStruct::StaticStruct()))
	{
		return false;
	}
	return bAllowStructExpansion;
}

TOptional<const UStruct*> SVariablePicker::FFieldExpander::GetExpandedFunction(const UFunction* Function) const
{
	return TOptional<const UStruct*>();
}

bool SVariablePicker::IsDirectlyCompatible(const FAnimNextParamType& TestType) const
{
	return Args.IsTypeCompatible(TestType);
}

bool SVariablePicker::IsPickableType(const FAnimNextParamType& TestType) const
{
	return IsDirectlyCompatible(TestType)
		&& (!Args.OnFilterVariableType.IsBound() || Args.OnFilterVariableType.Execute(TestType) == EFilterVariableResult::Include);
}

bool SVariablePicker::HasPickableStructMember(const UScriptStruct* Struct) const
{
	return FUtils::FindCompatibleStructProperty(Struct, [this](const FAnimNextParamType& InLeafType){ return IsPickableType(InLeafType); });
}

}

#undef LOCTEXT_NAMESPACE
