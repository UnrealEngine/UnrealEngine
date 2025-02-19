// Copyright Epic Games, Inc. All Rights Reserved.

#include "BlendProfileStandaloneFactory.h"
#include "BlendProfileStandalone.h"
#include "Modules/ModuleManager.h"
#include "SkeletonHierarchyTableType.h"
#include "MaskProfile/HierarchyTableTypeMask.h"
#include "HierarchyTableEditorModule.h"

UBlendProfileStandaloneFactory::UBlendProfileStandaloneFactory()
{
	SupportedClass = UBlendProfileStandalone::StaticClass();
	bCreateNew = true;
}

UObject* UBlendProfileStandaloneFactory::FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn)
{
	TObjectPtr<UBlendProfileStandalone> BlendProfile = NewObject<UBlendProfileStandalone>(InParent, Class, Name, Flags, Context);
	BlendProfile->Table = NewObject<UHierarchyTable>(BlendProfile);

	// TODO: Steamline hierarchy table creation API

	FInstancedStruct TableMetadata(FHierarchyTable_TableType_Skeleton::StaticStruct());
	BlendProfile->Table->Initialize(TableMetadata, FHierarchyTable_ElementType_Mask::StaticStruct());

	FHierarchyTableEditorModule& HierarchyTableModule = FModuleManager::GetModuleChecked<FHierarchyTableEditorModule>("HierarchyTableEditor");
	const TObjectPtr<UHierarchyTable_TableTypeHandler> TableHandler = HierarchyTableModule.CreateTableHandler(BlendProfile->Table);
	check(TableHandler);

	TableHandler->FactoryConfigureProperties(TableMetadata);
	BlendProfile->Table->Initialize(TableMetadata, FHierarchyTable_ElementType_Mask::StaticStruct());

	TableHandler->SetHierarchyTable(BlendProfile->Table);
	TableHandler->ConstructHierarchy();

	return BlendProfile;
}

bool UBlendProfileStandaloneFactory::ConfigureProperties()
{
	return true;
}