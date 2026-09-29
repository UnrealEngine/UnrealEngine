// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimTreeAssetFactory.h"
#include "Editor.h"
#include "UAF/AnimNodeCore/UAFAnimTree.h"
#include "AnimNode/UAFAnimTree_EditorData.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimTreeAssetFactory)

UUAFAnimTreeAssetFactory::UUAFAnimTreeAssetFactory()
{
	bCreateNew = true;
	bEditAfterNew = true;
	SupportedClass = UE::UAF::UUAFAnimTree::StaticClass();
}

UObject* UUAFAnimTreeAssetFactory::FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn, FName CallingContext)
{
	UE::UAF::UUAFAnimTree* NewUAFAnimTree =  NewObject<UE::UAF::UUAFAnimTree>(InParent, Class, Name, Flags);
	
	// Create internal editor data
	UUAFAnimTree_EditorData* EditorData = NewObject<UUAFAnimTree_EditorData>(NewUAFAnimTree, TEXT("EditorData"), RF_Transactional);
	NewUAFAnimTree->SetEditorData(EditorData);
	EditorData->Initialize(/*bRecompileVM*/false);

	return NewUAFAnimTree;
}
