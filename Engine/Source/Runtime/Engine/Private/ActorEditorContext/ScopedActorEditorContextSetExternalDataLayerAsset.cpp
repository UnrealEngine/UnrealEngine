// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_EDITOR

#include "ActorEditorContext/ScopedActorEditorContextSetExternalDataLayerAsset.h"
#include "Editor/IEditorActorEditorContextProvider.h"
#include "WorldPartition/DataLayer/IDataLayerEditorModule.h"
#include "Modules/ModuleManager.h"

FScopedActorEditorContextSetExternalDataLayerAsset::FScopedActorEditorContextSetExternalDataLayerAsset(const UExternalDataLayerAsset* InExternalDataLayerAsset)
{
	const bool bDuplicateContext = true;
	GEditorActorEditorContextProvider->PushContext(bDuplicateContext);
	IDataLayerEditorModule& DataLayerEditorModule = FModuleManager::LoadModuleChecked<IDataLayerEditorModule>("DataLayerEditor");
	DataLayerEditorModule.SetActorEditorContextCurrentExternalDataLayer(InExternalDataLayerAsset);
}

FScopedActorEditorContextSetExternalDataLayerAsset::~FScopedActorEditorContextSetExternalDataLayerAsset()
{
	GEditorActorEditorContextProvider->PopContext();
}

#endif