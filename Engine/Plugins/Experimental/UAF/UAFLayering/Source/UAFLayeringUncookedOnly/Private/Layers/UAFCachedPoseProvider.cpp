// Copyright Epic Games, Inc. All Rights Reserved.


#include "Layers/UAFCachedPoseProvider.h"

#include "ISinglePropertyView.h"
#include "UAF/AnimNodes/UAFPushCachedPoseNode.h"
#include "AnimNodes/UAFLayerAnimNode.h"
#include "Components/HorizontalBox.h"
#include "Layers/UAFLayer.h"
#include "Modules/ModuleManager.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBox.h"

bool FUAFCachedPoseProvider::CreateLayerContentAnimNodeDesc(const UE::UAF::Layering::FLayerAnimNodeCreationContext& LayerCreationContext, UE::UAF::FUAFAnimNodeDescEx& OutAnimNodeData)
{
	TInstancedStruct<UE::UAF::FUAFPushCachedPoseNodeDesc> CachedPoseAnimNodeDesc = TInstancedStruct<UE::UAF::FUAFPushCachedPoseNodeDesc>::Make();
	CachedPoseAnimNodeDesc->CachedPoseName = CachedPoseName;
	
	OutAnimNodeData = UE::UAF::FUAFAnimNodeDescEx::Make(CachedPoseAnimNodeDesc, ModifierNodes);
	return true;
}

TSharedRef<SWidget> FUAFCachedPoseProvider::CreateLayerContentWidget(UUAFLayer* InLayer)
{
	TSharedRef<UE::UAF::Layering::FCachedPoseLayerStructureDataProvider> LayerDataProvider = MakeShared<UE::UAF::Layering::FCachedPoseLayerStructureDataProvider>(&InLayer->GetLayerContentProvider());
	FPropertyEditorModule& PropertyEditorModule = FModuleManager::Get().LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	
	FSinglePropertyParams DefaultPropertyArgs;
	DefaultPropertyArgs.NamePlacement = EPropertyNamePlacement::Hidden;
	DefaultPropertyArgs.bHideResetToDefault = true;
	DefaultPropertyArgs.bHideAssetThumbnail = true;

	TSharedPtr<ISinglePropertyView> LayerBlendModePropertyView = PropertyEditorModule.CreateSingleProperty(LayerDataProvider, GET_MEMBER_NAME_CHECKED(FUAFCachedPoseProvider, CachedPoseName), DefaultPropertyArgs);
	
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.VAlign(EVerticalAlignment::VAlign_Center)
		[
			LayerBlendModePropertyView.ToSharedRef()
		];
}

namespace UE::UAF::Layering
{
	bool FCachedPoseLayerStructureDataProvider::IsValid() const
	{
		return LayerProvider != nullptr && LayerProvider->IsValid();
	}

	const UStruct* FCachedPoseLayerStructureDataProvider::GetBaseStructure() const
	{
		return FUAFCachedPoseProvider::StaticStruct();
	}

	void FCachedPoseLayerStructureDataProvider::GetInstances(TArray<TSharedPtr<FStructOnScope>>& OutInstances, const UStruct* ExpectedBaseStructure) const
	{
		if (IsValid())
		{
			const bool bCompatibleStructType = LayerProvider->GetScriptStruct() == ExpectedBaseStructure;
			if (bCompatibleStructType)
			{
				uint8* Memory = LayerProvider->GetMutableMemory();
				OutInstances.Add(MakeShareable(new FStructOnScope(LayerProvider->GetScriptStruct(), Memory)));
			}
		}
	}
}
