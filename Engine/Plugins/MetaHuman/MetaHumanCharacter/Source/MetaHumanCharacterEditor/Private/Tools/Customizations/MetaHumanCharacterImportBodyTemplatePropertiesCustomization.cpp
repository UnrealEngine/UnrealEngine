// Copyright Epic Games, Inc. All Rights Reserved.
#include "MetaHumanCharacterImportBodyTemplatePropertiesCustomization.h"

#include "Tools/Customizations/MetaHumanCharacterImportTemplatePropertiesCustomization.h"
#include "Tools/MetaHumanCharacterEditorConformTool.h"
#include "DetailLayoutBuilder.h"
#include "DetailCategoryBuilder.h"
#include "PropertyHandle.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Engine/StaticMesh.h" 
#include "Engine/SkeletalMesh.h" 

#define LOCTEXT_NAMESPACE "MetaHumanCharacterEditor"

TSharedRef<IDetailCustomization> FMetaHumanCharacterImportBodyTemplatePropertiesCustomization::MakeInstance()
{
	return MakeShareable(new FMetaHumanCharacterImportBodyTemplatePropertiesCustomization);
}

void FMetaHumanCharacterImportBodyTemplatePropertiesCustomization::CustomizeDetails(IDetailLayoutBuilder& InDetailBuilder)
{
	TArray<TWeakObjectPtr<UObject>> Objects;
	InDetailBuilder.GetObjectsBeingCustomized(Objects);

	UObject* SelectedObject = Objects.Num() > 0 ? Objects[0].Get() : nullptr;
	if (!SelectedObject)
	{
		return;
	}

	FProperty* MeshProperty = SelectedObject->GetClass()->FindPropertyByName("Mesh");
	if (!MeshProperty)
	{
		return;
	}
	TSharedPtr<IPropertyHandle> MeshHandle = InDetailBuilder.GetProperty("Mesh");
	TSharedPtr<IPropertyHandle> ConformBodyParamsHandle = InDetailBuilder.GetProperty("ConformBodyParams");	
	TSharedPtr<IPropertyHandle> ImportMeshHandle = ConformBodyParamsHandle->GetChildHandle("bImportMesh");
	if (!ImportMeshHandle || !ImportMeshHandle->IsValidHandle())
	{
		return;
	}
	
	TSharedPtr<IPropertyHandle> GenerateDeformationSystemHandle = ConformBodyParamsHandle->GetChildHandle("bGenerateDeformationSystem");
	if (!GenerateDeformationSystemHandle || !GenerateDeformationSystemHandle->IsValidHandle())
	{
		return;
	}
	
	TSharedPtr<IPropertyHandle> ImportCoreSkeletonJointsHandle = ConformBodyParamsHandle->GetChildHandle("bImportCoreSkeletonJoints");
	if (!ImportCoreSkeletonJointsHandle || !ImportCoreSkeletonJointsHandle->IsValidHandle())
	{
		return;
	}
	
	TSharedPtr<IPropertyHandle> ImportHelperJointsHandle = ConformBodyParamsHandle->GetChildHandle("bImportHelperJoints");
	if (!ImportHelperJointsHandle || !ImportHelperJointsHandle->IsValidHandle())
	{
		return;
	}

	TAttribute<bool> IsSkelMeshFun = TAttribute<bool>::CreateLambda([MeshProperty, MeshHandle]
	{
		if (CastField<FSoftObjectProperty>(MeshProperty)) // check it is a soft object property first
			{
				// get the type of mesh from the property handle. Because this is a soft object ptr, we need to use the asset registry as
				// it won't necessarily be loaded / resolved
				void* AssetPtr;
				if (MeshHandle->GetValueData(AssetPtr) == FPropertyAccess::Success)
				{
					TSoftObjectPtr<UObject>* MeshSoftObjectPtr = static_cast<TSoftObjectPtr<UObject>*>(AssetPtr); // we need an explicit cast from the value data 

					if (MeshSoftObjectPtr)
					{
						// Get the asset path and look for it in the asset registry
						FSoftObjectPath AssetPath = MeshSoftObjectPtr->ToString();
						FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
						FAssetData AssetData = AssetRegistryModule.Get().GetAssetByObjectPath(AssetPath);

						if (AssetData.IsValid() && AssetData.GetClass()->IsChildOf(USkeletalMesh::StaticClass()))
						{
							return true;
						}
					}
				}
			}
			return false;
	});

	IDetailCategoryBuilder& FileCategory = InDetailBuilder.EditCategory("Asset", FText::GetEmpty(), ECategoryPriority::Important);
	FileCategory.SetSortOrder(10);

	IDetailCategoryBuilder& ImportTemplateCategory = InDetailBuilder.EditCategory("Import Template Options");
	ImportTemplateCategory.SetSortOrder(20);
	MeshHandle->SetOnPropertyValueChanged(FSimpleDelegate::CreateLambda([IsSkelMeshFun, ImportCoreSkeletonJointsHandle, ImportHelperJointsHandle]
		{
			bool IsSkelMesh = IsSkelMeshFun.Get(false);
			if (!IsSkelMesh)
			{
				ImportCoreSkeletonJointsHandle->SetValue(false);
				ImportCoreSkeletonJointsHandle->SetValue(false);
			}
		}));
	ImportMeshHandle->SetOnPropertyValueChanged(FSimpleDelegate::CreateLambda([ImportMeshHandle, GenerateDeformationSystemHandle]
	{
		bool bImportMesh = false;
		if (ImportMeshHandle->GetValue(bImportMesh) == FPropertyAccess::Success)
		{
			GenerateDeformationSystemHandle->SetValue(bImportMesh);
		}			
	}));
	
	ImportTemplateCategory.AddProperty(ImportMeshHandle);
	ImportTemplateCategory.AddProperty(GenerateDeformationSystemHandle)
		.IsEnabled(TAttribute<bool>::CreateLambda([ImportMeshHandle]
			{
				bool bImportMesh = false;
				ImportMeshHandle->GetValue(bImportMesh);
				return bImportMesh;
			}));
	ImportTemplateCategory.AddProperty(ImportCoreSkeletonJointsHandle).IsEnabled(IsSkelMeshFun);
	ImportTemplateCategory.AddProperty(ImportHelperJointsHandle).IsEnabled(IsSkelMeshFun);
}

#undef LOCTEXT_NAMESPACE