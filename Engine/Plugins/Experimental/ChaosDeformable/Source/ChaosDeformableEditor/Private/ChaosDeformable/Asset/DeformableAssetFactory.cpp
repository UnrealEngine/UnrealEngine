// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosDeformable/Asset/DeformableAssetFactory.h"
#include "ChaosDeformable/Asset/DeformableAssetTemplateRewrite.h"
#include "ChaosDeformable/DeformableAsset.h"
#include "ChaosDeformable/DeformableComponent.h"
#include "Dataflow/AssetDefinition_DataflowAsset.h"
#include "Editor.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DeformableAssetFactory)


#define LOCTEXT_NAMESPACE "ChaosDeformable"

/////////////////////////////////////////////////////
// DeformableFactory

UDeformableAssetFactory::UDeformableAssetFactory(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bCreateNew = true;
	bEditAfterNew = true;
	SupportedClass = UDeformableAsset::StaticClass();
}

UObject* UDeformableAssetFactory::FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn)
{
	UDeformableAsset* NewDeformable = NewObject<UDeformableAsset>(InParent, Class, Name, Flags | RF_Transactional | RF_Public | RF_Standalone);
	if (NewDeformable)
	{
		UE::DataflowAssetDefinitionHelpers::SetDataflowFromTemplatePicker(NewDeformable);
		UE::Chaos::Deformable::RewriteTemplateTerminals(NewDeformable);
		NewDeformable->Modify();
	}
	return NewDeformable;
}

#undef LOCTEXT_NAMESPACE




