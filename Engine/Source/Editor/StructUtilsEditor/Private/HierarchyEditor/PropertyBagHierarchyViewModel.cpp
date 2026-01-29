// Copyright Epic Games, Inc. All Rights Reserved.

#include "HierarchyEditor/PropertyBagHierarchyViewModel.h"

#include "IDetailTreeNode.h"
#include "IPropertyUtilities.h"
#include "PropertyBagDetails.h"
#include "PropertyHandle.h"
#include "PropertyPath.h"
#include "StructUtilsEditorUtilsPrivate.h"
#include "StructUtilsMetadata.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Modules/ModuleManager.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Editor.h"

#define LOCTEXT_NAMESPACE "PropertyBagHierarchyEditor"

void UPropertyBagHierarchyProperty::Initialize(const FPropertyBagPropertyDesc& InPropertyDesc)
{
	SetIdentity(ConstructIdentity(InPropertyDesc));
}

FHierarchyElementIdentity UPropertyBagHierarchyProperty::ConstructIdentity(const FPropertyBagPropertyDesc& PropertyDesc)
{
	return FHierarchyElementIdentity({PropertyDesc.ID}, {});
}

FGuid UPropertyBagHierarchyProperty::GetPropertyId() const
{
	if (Identity.Guids.Num() == 1)
	{
		return Identity.Guids[0];
	}
	
	return FGuid();
}

FPropertyBagHierarchyPropertyViewModel::FPropertyBagHierarchyPropertyViewModel(UPropertyBagHierarchyProperty* InProperty, TSharedRef<FHierarchyElementViewModel> InParent, TWeakObjectPtr<UDataHierarchyViewModelBase> InHierarchyViewModel)
	: FHierarchyItemViewModel(InProperty, InParent, InHierarchyViewModel)
{
	
}

bool FPropertyBagHierarchyPropertyViewModel::DoesExternalDataStillExist(const UHierarchyDataRefreshContext* Context) const
{
	// If the property desc doesn't exist at all anymore, we delete it
	const FPropertyBagPropertyDesc* Desc = GetPropertyDesc();
	if (Desc == nullptr)
	{
		return false;
	}
	
	TSharedPtr<IPropertyHandle> PropertyBagHandle = Cast<UPropertyBagHierarchyViewModel>(HierarchyViewModel.Get())->GetPropertyBagHandle();
	
	// If the handle is not valid, we assume the data still exists. Handle might have just become invalidated.
	if (!PropertyBagHandle.IsValid() || !PropertyBagHandle->IsValidHandle())
	{
		return true;
	}
	
	// Alternatively, if the hierarchy type has changed, we also delete it. This can be the case if the user changes the underlying property type.
	// @TODO (ME) Ideally we would create the new hierarchy element in place, but for now we accept deleting it automatically
	if (const UPropertyBagSchema* PropertyBagSchemaCDO = UE::StructUtils::ExtractPropertyBagSchemaCDO(PropertyBagHandle.ToSharedRef()))
	{
		TSubclassOf<UPropertyBagHierarchyProperty> Type = PropertyBagSchemaCDO->GetHierarchyPropertyType(*Desc);
		if (Type != GetData()->GetClass())
		{
			return false;
		}
	}
	
	return true;
}

const FPropertyBagPropertyDesc* FPropertyBagHierarchyPropertyViewModel::GetPropertyDesc() const
{
	return Cast<UPropertyBagHierarchyViewModel>(HierarchyViewModel)->GetPropertyDescForProperty(GetData<UPropertyBagHierarchyProperty>()->GetPropertyId());
}

void FPropertyBagHierarchyPropertyViewModel::PostEditChange(const FPropertyChangedEvent& PropertyChangedEvent, FProperty* PropertyThatChanged)
{
	if (PropertyChangedEvent.Property)
	{
		if (PropertyChangedEvent.Property->GetName() == GET_MEMBER_NAME_CHECKED(UPropertyBagHierarchyProperty, Tooltip))
		{
			UE::StructUtils::ApplyChangesToSinglePropertyDesc(
				LOCTEXT("ChangedTooltip", "Changed tooltip"),
				*GetPropertyDesc(),
				Cast<UPropertyBagHierarchyViewModel>(HierarchyViewModel)->GetPropertyBagHandle(),
				[Tooltip = GetData<UPropertyBagHierarchyProperty>()->Tooltip](FPropertyBagPropertyDesc& Desc)
					{
						// If empty, remove the specifier
						if (Tooltip.IsEmpty())
						{
							Desc.RemoveMetadata(UE::StructUtils::Metadata::Specifiers::ToolTipName);
						}
						else
						{
							Desc.SetMetaData(UE::StructUtils::Metadata::Specifiers::ToolTipName, Tooltip.ToString());
						}
					});
		}
		
		if (PropertyChangedEvent.Property->GetName() == GET_MEMBER_NAME_CHECKED(UPropertyBagHierarchyProperty, bAdvanced))
		{
			UE::StructUtils::ApplyChangesToSinglePropertyDesc(
				LOCTEXT("ToggleAdvanced", "Toggled advance"),
				*GetPropertyDesc(),
				Cast<UPropertyBagHierarchyViewModel>(HierarchyViewModel)->GetPropertyBagHandle(),
				[bInAdvanced = GetData<UPropertyBagHierarchyProperty>()->bAdvanced](FPropertyBagPropertyDesc& Desc)
					{
						if (bInAdvanced)
						{
							Desc.PropertyFlags |= CPF_AdvancedDisplay;
						}
						else
						{
							Desc.PropertyFlags &= ~CPF_AdvancedDisplay;
						}
					});
		}
	}
	
	Cast<UPropertyBagHierarchyViewModel>(HierarchyViewModel)->RebuildDetails();
}

FString FPropertyBagHierarchyPropertyViewModel::ToString() const
{
	const FPropertyBagPropertyDesc* Desc = GetPropertyDesc();
	return Desc ? Desc->Name.ToString() : TEXT("Unidentified");
}

FPropertyBagHierarchyNumericPropertyViewModel::FPropertyBagHierarchyNumericPropertyViewModel(UPropertyBagHierarchyNumericProperty* InProperty, TSharedRef<FHierarchyElementViewModel> InParent, TWeakObjectPtr<UDataHierarchyViewModelBase> InHierarchyViewModel)
	: FPropertyBagHierarchyPropertyViewModel(InProperty, InParent, InHierarchyViewModel)
{
}

void FPropertyBagHierarchyNumericPropertyViewModel::PostEditChange(const FPropertyChangedEvent& PropertyChangedEvent, FProperty* PropertyThatChanged)
{
	if (PropertyChangedEvent.Property)
	{
		
		if (PropertyChangedEvent.Property->GetName() == GET_MEMBER_NAME_CHECKED(UPropertyBagHierarchyNumericProperty, bUseClampMin))
		{
			UE::StructUtils::ApplyChangesToSinglePropertyDesc(
				LOCTEXT("ChangedUseClampMin", "Changed Use Clamp Min"),
				*GetPropertyDesc(),
				Cast<UPropertyBagHierarchyViewModel>(HierarchyViewModel)->GetPropertyBagHandle(),
				[bUseClampMin = GetData<UPropertyBagHierarchyNumericProperty>()->bUseClampMin, ClampMin = GetData<UPropertyBagHierarchyNumericProperty>()->ClampMin](FPropertyBagPropertyDesc& Desc)
					{
						if (bUseClampMin)
						{
							Desc.SetMetaData(UE::StructUtils::Metadata::Specifiers::ClampMinName, FString::SanitizeFloat(ClampMin));
						}
						else
						{
							Desc.RemoveMetadata(UE::StructUtils::Metadata::Specifiers::ClampMinName);
						}
					});
		}
		
		if (PropertyChangedEvent.Property->GetName() == GET_MEMBER_NAME_CHECKED(UPropertyBagHierarchyNumericProperty, ClampMin))
		{
			UE::StructUtils::ApplyChangesToSinglePropertyDesc(
				LOCTEXT("ChangedClampMin", "Changed Clamp Min"),
				*GetPropertyDesc(),
				Cast<UPropertyBagHierarchyViewModel>(HierarchyViewModel)->GetPropertyBagHandle(),
				[ClampMin = GetData<UPropertyBagHierarchyNumericProperty>()->ClampMin](FPropertyBagPropertyDesc& Desc)
					{
						Desc.SetMetaData(UE::StructUtils::Metadata::Specifiers::ClampMinName, FString::SanitizeFloat(ClampMin));
					});
		}
		
		if (PropertyChangedEvent.Property->GetName() == GET_MEMBER_NAME_CHECKED(UPropertyBagHierarchyNumericProperty, bUseClampMax))
		{
			UE::StructUtils::ApplyChangesToSinglePropertyDesc(
				LOCTEXT("ChangedUseClampMax", "Changed Use Clamp Max"),
				*GetPropertyDesc(),
				Cast<UPropertyBagHierarchyViewModel>(HierarchyViewModel)->GetPropertyBagHandle(),
				[bUseClampMax = GetData<UPropertyBagHierarchyNumericProperty>()->bUseClampMax, ClampMax = GetData<UPropertyBagHierarchyNumericProperty>()->ClampMax](FPropertyBagPropertyDesc& Desc)
					{
						if (bUseClampMax)
						{
							Desc.SetMetaData(UE::StructUtils::Metadata::Specifiers::ClampMaxName, FString::SanitizeFloat(ClampMax));
						}
						else
						{
							Desc.RemoveMetadata(UE::StructUtils::Metadata::Specifiers::ClampMaxName);
						}
					});
		}
		
		if (PropertyChangedEvent.Property->GetName() == GET_MEMBER_NAME_CHECKED(UPropertyBagHierarchyNumericProperty, ClampMax))
		{
			UE::StructUtils::ApplyChangesToSinglePropertyDesc(
				LOCTEXT("ChangedClampMax", "Changed Clamp Max"),
				*GetPropertyDesc(),
				Cast<UPropertyBagHierarchyViewModel>(HierarchyViewModel)->GetPropertyBagHandle(),
				[ClampMax = GetData<UPropertyBagHierarchyNumericProperty>()->ClampMax](FPropertyBagPropertyDesc& Desc)
					{
						Desc.SetMetaData(UE::StructUtils::Metadata::Specifiers::ClampMaxName, FString::SanitizeFloat(ClampMax));
					});
		}
		
		if (PropertyChangedEvent.Property->GetName() == GET_MEMBER_NAME_CHECKED(UPropertyBagHierarchyNumericProperty, bUseUIMin))
		{
			UE::StructUtils::ApplyChangesToSinglePropertyDesc(
				LOCTEXT("ChangedUseUIMin", "Changed Use UI Min"),
				*GetPropertyDesc(),
				Cast<UPropertyBagHierarchyViewModel>(HierarchyViewModel)->GetPropertyBagHandle(),
				[bUseUIMin = GetData<UPropertyBagHierarchyNumericProperty>()->bUseUIMin, UIMin = GetData<UPropertyBagHierarchyNumericProperty>()->UIMin](FPropertyBagPropertyDesc& Desc)
					{
						if (bUseUIMin)
						{
							Desc.SetMetaData(UE::StructUtils::Metadata::Specifiers::UIMinName, FString::SanitizeFloat(UIMin));
						}
						else
						{
							Desc.RemoveMetadata(UE::StructUtils::Metadata::Specifiers::UIMinName);
						}
					});
		}
		
		if (PropertyChangedEvent.Property->GetName() == GET_MEMBER_NAME_CHECKED(UPropertyBagHierarchyNumericProperty, UIMin))
		{
			UE::StructUtils::ApplyChangesToSinglePropertyDesc(
				LOCTEXT("ChangedUIMin", "Changed UI Min"),
				*GetPropertyDesc(),
				Cast<UPropertyBagHierarchyViewModel>(HierarchyViewModel)->GetPropertyBagHandle(),
				[UIMin = GetData<UPropertyBagHierarchyNumericProperty>()->UIMin](FPropertyBagPropertyDesc& Desc)
					{
						Desc.SetMetaData(UE::StructUtils::Metadata::Specifiers::UIMinName, FString::SanitizeFloat(UIMin));
					});
		}
		
		if (PropertyChangedEvent.Property->GetName() == GET_MEMBER_NAME_CHECKED(UPropertyBagHierarchyNumericProperty, bUseUIMax))
		{
			UE::StructUtils::ApplyChangesToSinglePropertyDesc(
				LOCTEXT("ChangedUseUIMax", "Changed Use UI Max"),
				*GetPropertyDesc(),
				Cast<UPropertyBagHierarchyViewModel>(HierarchyViewModel)->GetPropertyBagHandle(),
				[bUseUIMax = GetData<UPropertyBagHierarchyNumericProperty>()->bUseUIMax, UIMax = GetData<UPropertyBagHierarchyNumericProperty>()->UIMax](FPropertyBagPropertyDesc& Desc)
					{
						if (bUseUIMax)
						{
							Desc.SetMetaData(UE::StructUtils::Metadata::Specifiers::UIMaxName, FString::SanitizeFloat(UIMax));
						}
						else
						{
							Desc.RemoveMetadata(UE::StructUtils::Metadata::Specifiers::UIMaxName);
						}
					});
		}
		
		if (PropertyChangedEvent.Property->GetName() == GET_MEMBER_NAME_CHECKED(UPropertyBagHierarchyNumericProperty, UIMax))
		{
			UE::StructUtils::ApplyChangesToSinglePropertyDesc(
				LOCTEXT("ChangedUIMax", "Changed UI Max"),
				*GetPropertyDesc(),
				Cast<UPropertyBagHierarchyViewModel>(HierarchyViewModel)->GetPropertyBagHandle(),
				[UIMax = GetData<UPropertyBagHierarchyNumericProperty>()->UIMax](FPropertyBagPropertyDesc& Desc)
					{
						Desc.SetMetaData(UE::StructUtils::Metadata::Specifiers::UIMaxName, FString::SanitizeFloat(UIMax));
					});
		}
		
		if (PropertyChangedEvent.Property->GetName() == GET_MEMBER_NAME_CHECKED(UPropertyBagHierarchyNumericProperty, bUseUnit))
		{
			UE::StructUtils::ApplyChangesToSinglePropertyDesc(
				LOCTEXT("ChangedUseUnit", "Changed Use Unit"),
				*GetPropertyDesc(),
				Cast<UPropertyBagHierarchyViewModel>(HierarchyViewModel)->GetPropertyBagHandle(),
				[bUseUnits = GetData<UPropertyBagHierarchyNumericProperty>()->bUseUnit, Unit = GetData<UPropertyBagHierarchyNumericProperty>()->Unit](FPropertyBagPropertyDesc& Desc)
					{
						if (bUseUnits)
						{
							Desc.SetMetaData(UE::StructUtils::Metadata::Specifiers::UnitsName, FUnitConversion::GetUnitDisplayString(Unit));
						}
						else
						{
							Desc.RemoveMetadata(UE::StructUtils::Metadata::Specifiers::UnitsName);
						}
					});
		}
		
		if (PropertyChangedEvent.Property->GetName() == GET_MEMBER_NAME_CHECKED(UPropertyBagHierarchyNumericProperty, Unit))
		{
			UE::StructUtils::ApplyChangesToSinglePropertyDesc(
				LOCTEXT("ChangedUnit", "Changed Unit"),
				*GetPropertyDesc(),
				Cast<UPropertyBagHierarchyViewModel>(HierarchyViewModel)->GetPropertyBagHandle(),
				[Unit = GetData<UPropertyBagHierarchyNumericProperty>()->Unit](FPropertyBagPropertyDesc& Desc)
					{
						Desc.SetMetaData(UE::StructUtils::Metadata::Specifiers::UnitsName, FUnitConversion::GetUnitDisplayString(Unit));
					});
		}
	}
	
	// This will refresh the details panel
	FPropertyBagHierarchyPropertyViewModel::PostEditChange(PropertyChangedEvent, PropertyThatChanged);
}

void UPropertyBagHierarchyViewModel::Initialize(TSharedRef<IPropertyHandle> InOriginalPropertyBagHandle, TSharedRef<IPropertyUtilities> InPropertyUtilities)
{
	FPropertyRowGeneratorArgs Args;
	PropertyRowGenerator = FModuleManager::Get().LoadModuleChecked<FPropertyEditorModule>("PropertyEditor").CreatePropertyRowGenerator(Args);
	
	PropertyUtilities = InPropertyUtilities;
	PropertyBagSchema = UE::StructUtils::ExtractPropertyBagSchemaCDO(InOriginalPropertyBagHandle);
	HierarchyRoot = UE::StructUtils::ExtractHierarchyRoot(InOriginalPropertyBagHandle);
	
	TArray<UObject*> OuterObjects;
	InOriginalPropertyBagHandle->GetOuterObjects(OuterObjects);
	
	if (OuterObjects.Num() != 1)
	{
		return;
	}
	
	OwningObject = OuterObjects[0];
	
	// The original handle will become invalidated if the details panel does a full refresh. We need to ensure it stays valid.
	// We cache the property path which allows us to find our generated handle again
	PropertyPathToPropertyBag = InOriginalPropertyBagHandle->CreateFPropertyPath();
	
	// We generate our own property handle now. Even this one can become invalid if changes to the property bag are made, but we can regenerate it now
	PropertyRowGenerator->SetObjects(OuterObjects);
	RegeneratePropertyBagHandle();	
	
	// We add the properties that don't currently exist in the hierarchy to the root.
	AddMissingPropertiesToRoot(false);
	
	Super::Initialize();
}

void UPropertyBagHierarchyViewModel::RegeneratePropertyBagHandle()
{
	if (!PropertyPathToPropertyBag.IsValid() || !PropertyRowGenerator.IsValid())
	{
		return;
	}
	
	if (TSharedPtr<IDetailTreeNode> TreeNode = FindNode(PropertyRowGenerator->GetRootTreeNodes(), PropertyPathToPropertyBag.ToSharedRef()))
	{
		GeneratedPropertyBagHandle = TreeNode->CreatePropertyHandle();
	}
}

const FPropertyBagPropertyDesc* UPropertyBagHierarchyViewModel::GetPropertyDescForProperty(FGuid PropertyId) const
{
	if (const FInstancedPropertyBag* PropertyBag = GetPropertyBag())
	{
		if (const UPropertyBag* PropertyBagStruct = PropertyBag->GetPropertyBagStruct())
		{
			return PropertyBagStruct->FindPropertyDescByID(PropertyId);
		}
	}
	
	return nullptr;
}

TConstArrayView<FPropertyBagPropertyDesc> UPropertyBagHierarchyViewModel::GetPropertyDescs() const
{
	if (const FInstancedPropertyBag* PropertyBag = GetPropertyBag())
	{
		if (const UPropertyBag* PropertyBagStruct = PropertyBag->GetPropertyBagStruct())
		{
			return PropertyBagStruct->GetPropertyDescs();
		}
	}
	
	return {};
}

void UPropertyBagHierarchyViewModel::RebuildDetails() const
{
	// We can't request a rebuild from the handle itself since it's not the same handle as in the details panel.
	// However, the property utilities remain stable, so we can force a refresh. This would have also invalidated the original handle.
	if (PropertyUtilities.IsValid())
	{
		PropertyUtilities.Pin()->RequestForceRefresh();
	}
}

void UPropertyBagHierarchyViewModel::Tick(float DeltaTime)
{
	// If our handle becomes invalid, we regenerate it. This can happen when adding new properties for example
	if (!GeneratedPropertyBagHandle.IsValid() || !GeneratedPropertyBagHandle->IsValidHandle())
	{
		RegeneratePropertyBagHandle();
	}
}

bool UPropertyBagHierarchyViewModel::IsTickable() const
{
	return !HasAnyFlags(RF_ClassDefaultObject);
}

TStatId UPropertyBagHierarchyViewModel::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(PropertyBagHierarchyViewModel, STATGROUP_Tickables);
}

UHierarchyRoot* UPropertyBagHierarchyViewModel::GetHierarchyRoot() const
{
	return HierarchyRoot.Get();
}

void UPropertyBagHierarchyViewModel::OnHierarchyChanged(const TInstancedStruct<FHierarchyChangedPayload>& Payload)
{
	Super::OnHierarchyChanged(Payload);
	
	if(Payload.IsValid())
	{
		if(Payload.GetScriptStruct() == FHierarchyChangedPayload_ElementsDeleted::StaticStruct())
		{
			TArray<TSharedPtr<FHierarchyElementViewModel>> DeletedElementViewModel = Payload.GetPtr<FHierarchyChangedPayload_ElementsDeleted>()->DeletedElementViewModels;
			
			bool bContainsHierarchyElement = DeletedElementViewModel.ContainsByPredicate([](TSharedPtr<FHierarchyElementViewModel> Candidate)
			{
				return Candidate->GetData()->IsA<UHierarchyCategory>() || Candidate->GetData()->IsA<UHierarchyItem>();
			});
			
			// By deleting a category we might have deleted contained properties. Readd them to the hierarchy.
			// Deleting properties isn't possible to do directly, but it might happen (e.g.: changing property type that warrants a new hierarchy type)
			if (bContainsHierarchyElement)
			{
				AddMissingPropertiesToRoot(true);
			}
		}
	}
	
	RebuildDetails();
}

TSubclassOf<UHierarchyCategory> UPropertyBagHierarchyViewModel::GetCategoryDataClass() const
{
	if (PropertyBagSchema.IsValid())
	{
		return PropertyBagSchema->GetHierarchyCategoryType();
	}
	
	return nullptr;
}

TSubclassOf<UHierarchySection> UPropertyBagHierarchyViewModel::GetSectionDataClass() const
{
	if (PropertyBagSchema.IsValid())
	{
		return PropertyBagSchema->GetHierarchySectionType();
	}
	
	return nullptr;
}

void UPropertyBagHierarchyViewModel::PrepareSourceItems(UHierarchyRoot* SourceRoot, TSharedPtr<FHierarchyRootViewModel> SourceRootViewModel)
{
	if (const FInstancedPropertyBag* PropertyBag = GetPropertyBag())
	{
		if (PropertyBagSchema.IsValid())
		{
			for (const FPropertyBagPropertyDesc& Desc : PropertyBag->GetPropertyBagStruct()->GetPropertyDescs())
			{
				TSubclassOf<UPropertyBagHierarchyProperty> PropertyClass = PropertyBagSchema->GetHierarchyPropertyType(Desc);
				if (ensure(PropertyClass))
				{
					UPropertyBagHierarchyProperty* HierarchyProperty = NewObject<UPropertyBagHierarchyProperty>(SourceRoot, PropertyClass);
					HierarchyProperty->Initialize(Desc);
					
					SourceRoot->GetChildrenMutable().Add(HierarchyProperty);
				}
			}
			
			SourceRootViewModel->SyncViewModelsToData();
		}
	}
}

TSharedPtr<FHierarchyElementViewModel> UPropertyBagHierarchyViewModel::CreateCustomViewModelForElement(UHierarchyElement* Element, TSharedPtr<FHierarchyElementViewModel> Parent)
{
	if (UPropertyBagHierarchyNumericProperty* NumericProperty = Cast<UPropertyBagHierarchyNumericProperty>(Element))
	{
		return MakeShared<FPropertyBagHierarchyNumericPropertyViewModel>(NumericProperty, Parent.ToSharedRef(), this);
	}
	
	if (UPropertyBagHierarchyProperty* Property = Cast<UPropertyBagHierarchyProperty>(Element))
	{
		return MakeShared<FPropertyBagHierarchyPropertyViewModel>(Property, Parent.ToSharedRef(), this);
	}
	
	return nullptr;
}

void UPropertyBagHierarchyViewModel::PostUndo(bool bSuccess)
{
	RebuildDetails();
	
	Super::PostUndo(bSuccess);
}

void UPropertyBagHierarchyViewModel::PostRedo(bool bSuccess)
{
	RebuildDetails();
	
	Super::PostRedo(bSuccess);
}

const FInstancedPropertyBag* UPropertyBagHierarchyViewModel::GetPropertyBag() const
{
	if (PropertyPathToPropertyBag.IsValid() && OwningObject.IsValid())
	{
		return PropertyPathToPropertyBag->GetLeafMostProperty().Property->ContainerPtrToValuePtr<FInstancedPropertyBag>(OwningObject.Get());
	}
	
	if (GeneratedPropertyBagHandle.IsValid() && GeneratedPropertyBagHandle->IsValidHandle())
	{
		void* DataPtr = nullptr;
		if (GeneratedPropertyBagHandle->GetValueData(DataPtr) == FPropertyAccess::Result::Success)
		{
			return (const FInstancedPropertyBag*) DataPtr;
		}
	}
	
	return nullptr; 
}

void UPropertyBagHierarchyViewModel::AddMissingPropertiesToRoot(bool bSendNotification)
{
	if (!HierarchyRoot.IsValid())
	{
		return;
	}
	
	TArray<UPropertyBagHierarchyProperty*> NewProperties;
	
	if (const FInstancedPropertyBag* PropertyBag = GetPropertyBag())
	{
		TArray<const UPropertyBagHierarchyProperty*> AllContainedProperties;
		HierarchyRoot->GetChildrenOfType(AllContainedProperties, true);
		
		if (PropertyBagSchema.IsValid())
		{
			for (const FPropertyBagPropertyDesc& Desc : PropertyBag->GetPropertyBagStruct()->GetPropertyDescs())
			{
				if (!AllContainedProperties.ContainsByPredicate([Desc](const UPropertyBagHierarchyProperty* Candidate)
				{
					return Candidate->GetPropertyId() == Desc.ID;
				}))
				{
					TSubclassOf<UPropertyBagHierarchyProperty> NewPropertyType = PropertyBagSchema->GetHierarchyPropertyType(Desc);
					
					if (NewPropertyType)
					{
						UPropertyBagHierarchyProperty* NewHierarchyProperty = NewObject<UPropertyBagHierarchyProperty>(HierarchyRoot.Get(), NewPropertyType);
						NewHierarchyProperty->Initialize(Desc);
						HierarchyRoot->GetChildrenMutable().Add(NewHierarchyProperty);
						NewProperties.Add(NewHierarchyProperty);
					}
				}
			}
		}		
	}
	
	if (NewProperties.Num() > 0)
	{
		if (HierarchyRootViewModel.IsValid())
		{
			HierarchyRootViewModel->SyncViewModelsToData();
		}
		
		if (bSendNotification)
		{
			FNotificationInfo Info(FText::FormatOrdered(LOCTEXT("AddedMissingPropertiesToRoot", "Added missing {0}|plural(one=property, other=properties) to the hierarchy root."), NewProperties.Num()));
			FSlateNotificationManager::Get().AddNotification(Info);
		}
	}
}

bool UPropertyBagHierarchyViewModel::FindPropertyHandleRecursive(const TSharedPtr<IPropertyHandle>& PropertyHandle, TSharedRef<FPropertyPath> PropertyPath)
{
	if (PropertyHandle && PropertyHandle->IsValidHandle())
	{
		uint32 ChildrenCount = 0;
		PropertyHandle->GetNumChildren(ChildrenCount);
		for (uint32 Index = 0; Index < ChildrenCount; ++Index)
		{
			TSharedPtr<IPropertyHandle> ChildHandle = PropertyHandle->GetChildHandle(Index);
			if (FindPropertyHandleRecursive(ChildHandle, PropertyPath))
			{
				return true;
			}
		}

		if (PropertyHandle->GetProperty())
		{
			if (FPropertyPath::AreEqual(PropertyHandle->CreateFPropertyPath().ToSharedRef(), PropertyPath))
			{
				return true;
			}
		}
	}

	return false;
}

TSharedPtr<IDetailTreeNode> UPropertyBagHierarchyViewModel::FindTreeNodeRecursive(const TSharedRef<IDetailTreeNode>& RootNode, TSharedRef<FPropertyPath> PropertyPath)
{
	TArray<TSharedRef<IDetailTreeNode>> Children;
	RootNode->GetChildren(Children);
	for (TSharedRef<IDetailTreeNode>& Child : Children)
	{
		TSharedPtr<IDetailTreeNode> FoundNode = FindTreeNodeRecursive(Child, PropertyPath);
		if (FoundNode.IsValid())
		{
			return FoundNode;
		}
	}

	TSharedPtr<IPropertyHandle> Handle = RootNode->CreatePropertyHandle();
	if (FindPropertyHandleRecursive(Handle, PropertyPath))
	{
		return RootNode;
	}

	return nullptr;
}

TSharedPtr<IDetailTreeNode> UPropertyBagHierarchyViewModel::FindNode(const TArray<TSharedRef<IDetailTreeNode>>& RootNodes, TSharedRef<FPropertyPath> PropertyPath)
{
	for (const TSharedRef<IDetailTreeNode>& CategoryNode : RootNodes)
	{
		TSharedPtr<IDetailTreeNode> FoundNode = FindTreeNodeRecursive(CategoryNode, PropertyPath);
		if (FoundNode.IsValid())
		{
			return FoundNode;
		}
	}

	return nullptr;
}

#undef LOCTEXT_NAMESPACE
