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

void FPropertyBagPropertyMetadata_Common::PostEditChange(const FPropertyChangedEvent& PropertyChangedEvent,	TSharedPtr<FPropertyBagHierarchyPropertyViewModel> PropertyViewModel)
{
	if (!PropertyViewModel.IsValid())
	{
		return;
	}
	UPropertyBagHierarchyViewModel* ViewModel = Cast<UPropertyBagHierarchyViewModel>(PropertyViewModel->GetHierarchyViewModel());
	
	if (PropertyChangedEvent.Property)
	{
		const FPropertyBagPropertyDesc* PropertyDesc = PropertyViewModel->GetPropertyDesc();
		
		if (PropertyDesc == nullptr)
		{
			return;
		}
		
		
		if (PropertyChangedEvent.Property->GetName() == GET_MEMBER_NAME_CHECKED(FPropertyBagPropertyMetadata_Common, Tooltip))
		{
			UE::StructUtils::ApplyChangesToSinglePropertyDesc(
				LOCTEXT("ChangedTooltip", "Changed tooltip"),
				*PropertyDesc,
				ViewModel->GetPropertyBagHandle(),
				[Tooltip = Tooltip](FPropertyBagPropertyDesc& Desc)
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
		
		if (PropertyChangedEvent.Property->GetName() == GET_MEMBER_NAME_CHECKED(FPropertyBagPropertyMetadata_Common, bAdvanced))
		{
			UE::StructUtils::ApplyChangesToSinglePropertyDesc(
				LOCTEXT("ToggleAdvanced", "Toggled advance"),
				*PropertyDesc,
				ViewModel->GetPropertyBagHandle(),
				[bInAdvanced = bAdvanced](FPropertyBagPropertyDesc& Desc)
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
}

void FPropertyBagPropertyMetadata_Numeric::PostEditChange(const FPropertyChangedEvent& PropertyChangedEvent, TSharedPtr<FPropertyBagHierarchyPropertyViewModel> PropertyViewModel)
{
	if (!PropertyViewModel.IsValid())
	{
		return;
	}
	
	UPropertyBagHierarchyViewModel* ViewModel = Cast<UPropertyBagHierarchyViewModel>(PropertyViewModel->GetHierarchyViewModel());
	
	if (PropertyChangedEvent.Property)
	{
		const FPropertyBagPropertyDesc* PropertyDesc = PropertyViewModel->GetPropertyDesc();
		
		if (PropertyDesc == nullptr)
		{
			return;
		}
		
		if (PropertyChangedEvent.Property->GetName() == GET_MEMBER_NAME_CHECKED(FPropertyBagPropertyMetadata_Numeric, bUseClampMin))
		{
			UE::StructUtils::ApplyChangesToSinglePropertyDesc(
				LOCTEXT("ChangedUseClampMin", "Changed Use Clamp Min"),
				*PropertyDesc,
				ViewModel->GetPropertyBagHandle(),
				[bUseClampMin = bUseClampMin, ClampMin = ClampMin](FPropertyBagPropertyDesc& Desc)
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
		
		if (PropertyChangedEvent.Property->GetName() == GET_MEMBER_NAME_CHECKED(FPropertyBagPropertyMetadata_Numeric, ClampMin))
		{
			UE::StructUtils::ApplyChangesToSinglePropertyDesc(
				LOCTEXT("ChangedClampMin", "Changed Clamp Min"),
				*PropertyDesc,
				ViewModel->GetPropertyBagHandle(),
				[ClampMin = ClampMin](FPropertyBagPropertyDesc& Desc)
					{
						Desc.SetMetaData(UE::StructUtils::Metadata::Specifiers::ClampMinName, FString::SanitizeFloat(ClampMin));
					});
		}
		
		if (PropertyChangedEvent.Property->GetName() == GET_MEMBER_NAME_CHECKED(FPropertyBagPropertyMetadata_Numeric, bUseClampMax))
		{
			UE::StructUtils::ApplyChangesToSinglePropertyDesc(
				LOCTEXT("ChangedUseClampMax", "Changed Use Clamp Max"),
				*PropertyDesc,
				ViewModel->GetPropertyBagHandle(),
				[bUseClampMax = bUseClampMax, ClampMax = ClampMax](FPropertyBagPropertyDesc& Desc)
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
		
		if (PropertyChangedEvent.Property->GetName() == GET_MEMBER_NAME_CHECKED(FPropertyBagPropertyMetadata_Numeric, ClampMax))
		{
			UE::StructUtils::ApplyChangesToSinglePropertyDesc(
				LOCTEXT("ChangedClampMax", "Changed Clamp Max"),
				*PropertyDesc,
				ViewModel->GetPropertyBagHandle(),
				[ClampMax = ClampMax](FPropertyBagPropertyDesc& Desc)
					{
						Desc.SetMetaData(UE::StructUtils::Metadata::Specifiers::ClampMaxName, FString::SanitizeFloat(ClampMax));
					});
		}
		
		if (PropertyChangedEvent.Property->GetName() == GET_MEMBER_NAME_CHECKED(FPropertyBagPropertyMetadata_Numeric, bUseUIMin))
		{
			UE::StructUtils::ApplyChangesToSinglePropertyDesc(
				LOCTEXT("ChangedUseUIMin", "Changed Use UI Min"),
				*PropertyDesc,
				ViewModel->GetPropertyBagHandle(),
				[bUseUIMin = bUseUIMin, UIMin = UIMin](FPropertyBagPropertyDesc& Desc)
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
		
		if (PropertyChangedEvent.Property->GetName() == GET_MEMBER_NAME_CHECKED(FPropertyBagPropertyMetadata_Numeric, UIMin))
		{
			UE::StructUtils::ApplyChangesToSinglePropertyDesc(
				LOCTEXT("ChangedUIMin", "Changed UI Min"),
				*PropertyDesc,
				ViewModel->GetPropertyBagHandle(),
				[UIMin = UIMin](FPropertyBagPropertyDesc& Desc)
					{
						Desc.SetMetaData(UE::StructUtils::Metadata::Specifiers::UIMinName, FString::SanitizeFloat(UIMin));
					});
		}
		
		if (PropertyChangedEvent.Property->GetName() == GET_MEMBER_NAME_CHECKED(FPropertyBagPropertyMetadata_Numeric, bUseUIMax))
		{
			UE::StructUtils::ApplyChangesToSinglePropertyDesc(
				LOCTEXT("ChangedUseUIMax", "Changed Use UI Max"),
				*PropertyDesc,
				ViewModel->GetPropertyBagHandle(),
				[bUseUIMax = bUseUIMax, UIMax = UIMax](FPropertyBagPropertyDesc& Desc)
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
		
		if (PropertyChangedEvent.Property->GetName() == GET_MEMBER_NAME_CHECKED(FPropertyBagPropertyMetadata_Numeric, UIMax))
		{
			UE::StructUtils::ApplyChangesToSinglePropertyDesc(
				LOCTEXT("ChangedUIMax", "Changed UI Max"),
				*PropertyDesc,
				ViewModel->GetPropertyBagHandle(),
				[UIMax = UIMax](FPropertyBagPropertyDesc& Desc)
					{
						Desc.SetMetaData(UE::StructUtils::Metadata::Specifiers::UIMaxName, FString::SanitizeFloat(UIMax));
					});
		}
		
		if (PropertyChangedEvent.Property->GetName() == GET_MEMBER_NAME_CHECKED(FPropertyBagPropertyMetadata_Numeric, bUseUnit))
		{
			UE::StructUtils::ApplyChangesToSinglePropertyDesc(
				LOCTEXT("ChangedUseUnit", "Changed Use Unit"),
				*PropertyDesc,
				ViewModel->GetPropertyBagHandle(),
				[bUseUnits = bUseUnit, Unit = Unit](FPropertyBagPropertyDesc& Desc)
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
		
		if (PropertyChangedEvent.Property->GetName() == GET_MEMBER_NAME_CHECKED(FPropertyBagPropertyMetadata_Numeric, Unit))
		{
			UE::StructUtils::ApplyChangesToSinglePropertyDesc(
				LOCTEXT("ChangedUnit", "Changed Unit"),
				*PropertyDesc,
				ViewModel->GetPropertyBagHandle(),
				[Unit = Unit](FPropertyBagPropertyDesc& Desc)
					{
						Desc.SetMetaData(UE::StructUtils::Metadata::Specifiers::UnitsName, FUnitConversion::GetUnitDisplayString(Unit));
					});
		}
	}
}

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

FInstancedStruct* UPropertyBagHierarchyProperty::FindOrAddPropertyMetaData(UScriptStruct* InScriptStruct)
{
	if (!ContainsPropertyMetaDataOfType(InScriptStruct))
	{
		return &PropertyMetadata.Values.Add_GetRef(FInstancedStruct(InScriptStruct));
	}
	
	return FindPropertyMetaDataOfTypeMutable(InScriptStruct);
}

bool UPropertyBagHierarchyProperty::ContainsPropertyMetaDataOfType(UScriptStruct* InScriptStruct)
{		
	FInstancedStruct* FoundStruct = PropertyMetadata.Values.FindByPredicate([InScriptStruct](const FInstancedStruct& Candidate)
	{
		return Candidate.GetScriptStruct() == InScriptStruct;
	});
	
	return FoundStruct ? true : false;
}

const FInstancedStruct* UPropertyBagHierarchyProperty::FindPropertyMetaDataOfType(UScriptStruct* InScriptStruct) const
{		
	const FInstancedStruct* FoundStruct = PropertyMetadata.Values.FindByPredicate([InScriptStruct](const FInstancedStruct& Candidate)
	{
		return Candidate.GetScriptStruct() == InScriptStruct;
	});
		
	if (FoundStruct)
	{
		return FoundStruct;
	}
		
	return nullptr;
}

FInstancedStruct* UPropertyBagHierarchyProperty::FindPropertyMetaDataOfTypeMutable(UScriptStruct* InScriptStruct)
{
	FInstancedStruct* FoundStruct = PropertyMetadata.Values.FindByPredicate([InScriptStruct](const FInstancedStruct& Candidate)
	{
		return Candidate.GetScriptStruct() == InScriptStruct;
	});
		
	if (FoundStruct)
	{
		return FoundStruct;
	}
		
	return nullptr;
}

FPropertyBagHierarchyPropertyViewModel::FPropertyBagHierarchyPropertyViewModel(UPropertyBagHierarchyProperty* InProperty, TSharedRef<FHierarchyElementViewModel> InParent, TWeakObjectPtr<UDataHierarchyViewModelBase> InHierarchyViewModel)
	: FHierarchyItemViewModel(InProperty, InParent, InHierarchyViewModel)
{
	
}

void FPropertyBagHierarchyPropertyViewModel::UpdateMetaData()
{
	const FPropertyBagPropertyDesc* Desc = GetPropertyDesc();
	if (Desc == nullptr)
	{
		return;
	}
	
	TSharedPtr<IPropertyHandle> PropertyBagHandle = Cast<UPropertyBagHierarchyViewModel>(HierarchyViewModel.Get())->GetPropertyBagHandle();
	
	// If the handle is not valid, we assume the data still exists. Handle might have just become invalidated.
	if (!PropertyBagHandle.IsValid() || !PropertyBagHandle->IsValidHandle())
	{
		return;
	}
	
	// We remove metadata that the schema says is not compatible, and add metadata that is.
	if (const UPropertyBagSchema* PropertyBagSchemaCDO = UE::StructUtils::ExtractPropertyBagSchemaCDO(PropertyBagHandle.ToSharedRef()))
	{
		TArray<UScriptStruct*> AvailableMetaDataTypes = PropertyBagSchemaCDO->GetHierarchyPropertyMetaDataTypes(*Desc);
		
		GetDataMutable<UPropertyBagHierarchyProperty>()->PropertyMetadata.Values.RemoveAll([AvailableMetaDataTypes](const FInstancedStruct& RemovalCandidate)
		{
			return !AvailableMetaDataTypes.Contains(RemovalCandidate.GetScriptStruct());
		});
		
		for (UScriptStruct* AvailableType : AvailableMetaDataTypes)
		{
			GetDataMutable<UPropertyBagHierarchyProperty>()->FindOrAddPropertyMetaData(AvailableType);
		}
		
		// In the end we sort to the same order as we the schema has defined
		GetDataMutable<UPropertyBagHierarchyProperty>()->PropertyMetadata.Values.Sort([AvailableMetaDataTypes](const FInstancedStruct& StructA, const FInstancedStruct& StructB)
		{
			return AvailableMetaDataTypes.IndexOfByKey(StructA.GetScriptStruct()) < AvailableMetaDataTypes.IndexOfByKey(StructB.GetScriptStruct()); 
		});
	}
}

bool FPropertyBagHierarchyPropertyViewModel::DoesExternalDataStillExist(const UHierarchyDataRefreshContext* Context) const
{
	// If the property desc doesn't exist anymore, we delete it	
	return GetPropertyDesc() ? true : false;
}

void FPropertyBagHierarchyPropertyViewModel::SyncViewModelsToDataInternal()
{
	UpdateMetaData();
}

const FPropertyBagPropertyDesc* FPropertyBagHierarchyPropertyViewModel::GetPropertyDesc() const
{
	return Cast<UPropertyBagHierarchyViewModel>(HierarchyViewModel)->GetPropertyDescForProperty(GetData<UPropertyBagHierarchyProperty>()->GetPropertyId());
}

void FPropertyBagHierarchyPropertyViewModel::PostEditChange(const FPropertyChangedEvent& PropertyChangedEvent, FProperty* PropertyThatChanged)
{
	if (PropertyChangedEvent.Property)
	{
		if (UScriptStruct* ScriptStruct = Cast<UScriptStruct>(PropertyChangedEvent.Property->Owner.ToUObject()))
		{
			FInstancedStruct* FoundStruct = GetDataMutable<UPropertyBagHierarchyProperty>()->PropertyMetadata.Values.FindByPredicate([ScriptStruct](const FInstancedStruct& Candidate)
			{
				return Candidate.GetScriptStruct() == ScriptStruct;
			});
			
			if (FoundStruct && FoundStruct->GetScriptStruct()->IsChildOf<FPropertyBagPropertyMetadata_Base>())
			{
				FoundStruct->GetMutablePtr<FPropertyBagPropertyMetadata_Base>()->PostEditChange(PropertyChangedEvent, SharedThis(this));
			}
		}
	}
	
	Cast<UPropertyBagHierarchyViewModel>(HierarchyViewModel)->RebuildDetails();
}

FString FPropertyBagHierarchyPropertyViewModel::ToString() const
{
	const FPropertyBagPropertyDesc* Desc = GetPropertyDesc();
	return Desc ? Desc->Name.ToString() : TEXT("Unidentified");
}

FPropertyBagHierarchyCategoryViewModel::FPropertyBagHierarchyCategoryViewModel(UPropertyBagHierarchyCategory* InCategory, TSharedRef<FHierarchyElementViewModel> InParent, TWeakObjectPtr<UDataHierarchyViewModelBase> InHierarchyViewModel)
	: FHierarchyCategoryViewModel(InCategory, InParent, InHierarchyViewModel)
{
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

void UPropertyBagHierarchyViewModel::OnHierarchyEvent(const TInstancedStruct<FHierarchyEventPayload>& Payload)
{
	Super::OnHierarchyEvent(Payload);
	
	if(Payload.IsValid())
	{
		if(Payload.GetScriptStruct() == FHierarchyEventPayload_ElementsDeleted::StaticStruct())
		{
			TArray<TSharedPtr<FHierarchyElementViewModel>> DeletedElementViewModel = Payload.GetPtr<FHierarchyEventPayload_ElementsDeleted>()->DeletedElementViewModels;
			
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

TSharedPtr<FHierarchyElementViewModel> UPropertyBagHierarchyViewModel::CreateCustomViewModelForElement(UHierarchyElement* Element, TSharedPtr<FHierarchyElementViewModel> Parent)
{	
	if (UPropertyBagHierarchyProperty* Property = Cast<UPropertyBagHierarchyProperty>(Element))
	{
		return MakeShared<FPropertyBagHierarchyPropertyViewModel>(Property, Parent.ToSharedRef(), this);
	}
	else if (UPropertyBagHierarchyCategory* Category = Cast<UPropertyBagHierarchyCategory>(Element))
	{
		return MakeShared<FPropertyBagHierarchyCategoryViewModel>(Category, Parent.ToSharedRef(), this);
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
					UPropertyBagHierarchyProperty* NewHierarchyProperty = NewObject<UPropertyBagHierarchyProperty>(HierarchyRoot.Get());
					NewHierarchyProperty->Initialize(Desc);
					HierarchyRoot->GetChildrenMutable().Add(NewHierarchyProperty);
					NewProperties.Add(NewHierarchyProperty);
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
