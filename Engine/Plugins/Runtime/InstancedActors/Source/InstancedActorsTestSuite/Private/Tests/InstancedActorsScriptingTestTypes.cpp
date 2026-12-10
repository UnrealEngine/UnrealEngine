// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InstancedActorsScriptingTestTypes.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "UObject/ConstructorHelpers.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(InstancedActorsScriptingTestTypes)

AInstancedActorsScriptingTestMeshActor::AInstancedActorsScriptingTestMeshActor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// the engine cube, so no test asset has to be checked in
	MeshComponent = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Mesh"));
	SetRootComponent(MeshComponent);
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CubeMesh(TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (CubeMesh.Succeeded())
	{
		MeshComponent->SetStaticMesh(CubeMesh.Object);
	}
}

AInstancedActorsScriptingTestEmptyActor::AInstancedActorsScriptingTestEmptyActor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

#if WITH_EDITOR
UInstancedActorsScriptingTestFailingActorFactory::UInstancedActorsScriptingTestFailingActorFactory(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// kept out of UEditorEngine::ActorFactories: only the instance a test inserts, armed with its class, is found there
	bShouldAutoRegister = false;
}

bool UInstancedActorsScriptingTestFailingActorFactory::CanCreateActorFrom(const FAssetData& AssetData, FText& OutErrorMsg)
{
	// the tests reach SpawnActor through UEditorEngine::FindActorFactoryForActorClass and CreateActor, neither of which asks this
	return false;
}

AActor* UInstancedActorsScriptingTestFailingActorFactory::SpawnActor(UObject* InAsset, ULevel* InLevel, const FTransform& InTransform
	, const FActorSpawnParameters& InSpawnParams)
{
	const int32 SpawnIndex = NumSpawns++;
	if (SpawnIndex >= FailAfter)
	{
		return nullptr;
	}
	return Super::SpawnActor(InAsset, InLevel, InTransform, InSpawnParams);
}
#endif // WITH_EDITOR
