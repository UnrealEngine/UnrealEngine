// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosDeformableBase/DeformableSKMClothingAssetBase.h"
#include "Modules/ModuleManager.h"
#include "UObject/UObjectBase.h"
#include "CoreGlobals.h"
#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailPropertyRow.h"
#include "IPropertyTypeCustomization.h"
#include "PropertyCustomizationHelpers.h"
#include "PropertyEditorModule.h"
#include "PropertyHandle.h"

namespace UE::Chaos::Deformable::Private
{
	/** Lists only the asset model's own simulation models in its Simulation Model dropdown. */
	class FDeformableSKMClothingAssetModelCustomization final : public IPropertyTypeCustomization
	{
	public:
		static TSharedRef<IPropertyTypeCustomization> MakeInstance()
		{
			return MakeShared<FDeformableSKMClothingAssetModelCustomization>();
		}

		virtual void CustomizeHeader(TSharedRef<IPropertyHandle> StructPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils) override
		{
			HeaderRow
				.NameContent()
				[
					StructPropertyHandle->CreatePropertyNameWidget()
				]
				.ValueContent()
				[
					StructPropertyHandle->CreatePropertyValueWidget()
				];
		}

		virtual void CustomizeChildren(TSharedRef<IPropertyHandle> StructPropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils) override
		{
			AssetModelHandle = StructPropertyHandle;

			uint32 NumChildren = 0;
			StructPropertyHandle->GetNumChildren(NumChildren);
			for (uint32 ChildIndex = 0; ChildIndex < NumChildren; ++ChildIndex)
			{
				const TSharedRef<IPropertyHandle> ChildHandle = StructPropertyHandle->GetChildHandle(ChildIndex).ToSharedRef();
				IDetailPropertyRow& PropertyRow = ChildBuilder.AddProperty(ChildHandle);
				if (ChildHandle->GetProperty()->GetFName() == GET_MEMBER_NAME_CHECKED(FDeformableSKMClothingAssetModel, SimulationModelId))
				{
					PropertyRow.CustomWidget()
						.NameContent()
						[
							ChildHandle->CreatePropertyNameWidget()
						]
						.ValueContent()
						[
							PropertyCustomizationHelpers::MakePropertyComboBox(ChildHandle, FOnGetPropertyComboBoxStrings::CreateSP(this, &FDeformableSKMClothingAssetModelCustomization::OnGetSimulationModelIds))
						];
				}
			}
		}

	private:
		void OnGetSimulationModelIds(TArray<TSharedPtr<FString>>& OutStrings, TArray<TSharedPtr<SToolTip>>& OutToolTips, TArray<bool>& OutRestrictedItems) const
		{
			TArray<UObject*> OuterObjects;
			AssetModelHandle->GetOuterObjects(OuterObjects);
			if (OuterObjects.Num() == 1)
			{
				if (const UDeformableSKMClothingAssetBase* const ClothingAsset = Cast<UDeformableSKMClothingAssetBase>(OuterObjects[0]))
				{
					for (const FString& SimulationModelId : ClothingAsset->GetAssetModelSimulationModelIds(AssetModelHandle->GetIndexInArray()))
					{
						OutStrings.Add(MakeShared<FString>(SimulationModelId));
					}
				}
			}
		}

		TSharedPtr<IPropertyHandle> AssetModelHandle;
	};
}

class FChaosDeformableBaseToolsModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		using namespace UE::Chaos::Deformable::Private;
		FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
		PropertyModule.RegisterCustomPropertyTypeLayout(FDeformableSKMClothingAssetModel::StaticStruct()->GetFName(),
			FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FDeformableSKMClothingAssetModelCustomization::MakeInstance));
	}

	virtual void ShutdownModule() override
	{
		if (UObjectInitialized() && !IsEngineExitRequested())
		{
			if (FPropertyEditorModule* const PropertyModule = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor"))
			{
				PropertyModule->UnregisterCustomPropertyTypeLayout(FDeformableSKMClothingAssetModel::StaticStruct()->GetFName());
			}
		}
	}
};

IMPLEMENT_MODULE(FChaosDeformableBaseToolsModule, ChaosDeformableBaseTools);
