// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosClothAsset/ClothAssetFactory.h"
#include "ChaosClothAsset/ClothAsset.h"
#include "Dataflow/AssetDefinition_DataflowAsset.h"
#include "HAL/IConsoleManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ClothAssetFactory)

#define LOCTEXT_NAMESPACE "ChaosClothAssetFactory"

DEFINE_LOG_CATEGORY_STATIC(LogChaosClothAssetFactory, Log, All);

namespace UE::Chaos::ClothAsset::Private
{
	static TAutoConsoleVariable<bool> CVarCreateWithEmbeddedDataflow(
		TEXT("p.ChaosClothAsset.CreateWithEmbeddedDataflow"),
		true,
		TEXT("Set how to create new Cloth Assets, either with embedded (default) or external (legacy) Dataflow assets.\n"));
}

UChaosClothAssetFactory::UChaosClothAssetFactory(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bEditorImport = true;
	bEditAfterNew = true;
	SupportedClass = UChaosClothAsset::StaticClass();
}

UObject* UChaosClothAssetFactory::FactoryCreateNew(UClass* Class, UObject* Parent, FName Name, EObjectFlags Flags, UObject* /*Context*/, FFeedbackContext* /*Warn*/)
{
	using namespace UE::Chaos::ClothAsset;

	static const FString TemplatePath = TEXT("/ChaosClothAssetEditor/ClothAssetTemplate.ClothAssetTemplate");
	static const TCHAR* AssetPrefix = TEXT("CA_");
	const bool bEmbedDataflow = Private::CVarCreateWithEmbeddedDataflow.GetValueOnAnyThread();
	return UE::DataflowAssetDefinitionHelpers::FactoryCreateNew(Class, Parent, Name, Flags, &TemplatePath, bEmbedDataflow, AssetPrefix);
}

FString UChaosClothAssetFactory::GetDefaultNewAssetName() const
{
	return FString(TEXT("CA_NewChaosClothAsset"));
}

#undef LOCTEXT_NAMESPACE
