// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/Customizations/MetaHumanCharacterImportBodyDNAPropertiesCustomization.h"
#include "Tools/MetaHumanCharacterEditorBodyConformTool.h"
#include "DetailLayoutBuilder.h"
#include "DetailCategoryBuilder.h"
#include "IPropertyUtilities.h"
#include "PropertyHandle.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterEditor"

TSharedRef<IDetailCustomization> FMetaHumanCharacterImportBodyDNAPropertiesCustomization::MakeInstance()
{
	return MakeShareable(new FMetaHumanCharacterImportBodyDNAPropertiesCustomization);
}

void FMetaHumanCharacterImportBodyDNAPropertiesCustomization::CustomizeDetails(IDetailLayoutBuilder& InDetailBuilder)
{
	TSharedPtr<IPropertyHandle> ImportBodyFromDNAParamsHandle = InDetailBuilder.GetProperty("ImportOptions");
	if (!ImportBodyFromDNAParamsHandle || !ImportBodyFromDNAParamsHandle->IsValidHandle())
	{
		return;
	}
	
	TSharedPtr<IPropertyHandle> ImportWholeRigHandle = ImportBodyFromDNAParamsHandle->GetChildHandle("bImportWholeRig");
	if (!ImportWholeRigHandle || !ImportWholeRigHandle->IsValidHandle())
	{
		return;
	}

	TSharedPtr<IPropertyHandle> ConformBodyParamsHandle = ImportBodyFromDNAParamsHandle->GetChildHandle("ConformBodyParams");
	if (!ConformBodyParamsHandle || !ConformBodyParamsHandle->IsValidHandle())
	{
		return;
	}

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

	TSharedPtr<IPropertyHandle> SetToMetaHumanAPoseHandle = ConformBodyParamsHandle->GetChildHandle("bSetToMetaHumanAPose");
	if (!SetToMetaHumanAPoseHandle || !SetToMetaHumanAPoseHandle->IsValidHandle())
	{
		return;
	}

	TSharedPtr<IPropertyHandle> EstimateJointsFromMeshHandle = ConformBodyParamsHandle->GetChildHandle("bEstimateJointsFromMesh");
	if (!EstimateJointsFromMeshHandle || !EstimateJointsFromMeshHandle->IsValidHandle())
	{
		return;
	}

	ImportWholeRigHandle->SetOnPropertyValueChanged(FSimpleDelegate::CreateLambda([&InDetailBuilder]
	{
		InDetailBuilder.ForceRefreshDetails();
	}));

	TAttribute<EVisibility> ShowFittingAttribute = TAttribute<EVisibility>::CreateLambda([ImportWholeRigHandle]
	{
		bool bImportWholeRig = false;
		ImportWholeRigHandle->GetValue(bImportWholeRig);
		return bImportWholeRig ? EVisibility::Hidden : EVisibility::Visible;
	});

	IDetailCategoryBuilder& FileCategory = InDetailBuilder.EditCategory("File", FText::GetEmpty(), ECategoryPriority::Important);
	FileCategory.SetSortOrder(10);

	IDetailCategoryBuilder& ImportDNACategory = InDetailBuilder.EditCategory("Import DNA Options");
	ImportDNACategory.SetSortOrder(20);
	
	ImportDNACategory.AddProperty(ImportMeshHandle).Visibility(ShowFittingAttribute);
	ImportDNACategory.AddProperty(GenerateDeformationSystemHandle).Visibility(ShowFittingAttribute);
	ImportDNACategory.AddProperty(ImportCoreSkeletonJointsHandle).Visibility(ShowFittingAttribute);
	ImportDNACategory.AddProperty(ImportHelperJointsHandle).Visibility(ShowFittingAttribute);
	ImportDNACategory.AddProperty(SetToMetaHumanAPoseHandle).Visibility(ShowFittingAttribute);
	// Disable Estimate Joints from Mesh if Set to MetaHuman A Pose option is enabled and true
	ImportDNACategory.AddProperty(EstimateJointsFromMeshHandle).Visibility(ShowFittingAttribute).IsEnabled(TAttribute<bool>::CreateLambda([SetToMetaHumanAPoseHandle]
	{
		if (SetToMetaHumanAPoseHandle->IsEditable())
		{
			bool bSetAPoseEnabled = false;
			SetToMetaHumanAPoseHandle->GetValue(bSetAPoseEnabled);
			return !bSetAPoseEnabled;
		}

		return true;
	}));
}

#undef LOCTEXT_NAMESPACE
