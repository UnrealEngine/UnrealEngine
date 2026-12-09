// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Streaming/EntityInitializer.h"
#include "Streaming/EntityStreamingCellInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "UObject/Package.h"
#include "UObject/LinkerInstancingContext.h"

IEntityInitializer::IEntityInitializer(const FParams& InParams)
	: Params(InParams)
{
	check(Params.World);
	if ((Params.World->GetNetMode() == NM_Client) && (Params.Mode == EMode::Uninitialize))
	{
		UpdateServerVisibility();
	}
}

IEntityInitializer::~IEntityInitializer()
{
	check(Params.World);
	if ((Params.World->GetNetMode() == NM_Client) && (Params.Mode == EMode::Initialize))
	{
		UpdateServerVisibility();
	}
}

void IEntityInitializer::UpdateServerVisibility()
{
	check(Params.World);
	check(Params.World->GetNetMode() == NM_Client);	

	FName CellPackageFName = Params.InitializeCell->PackageName;

#if !WITH_EDITOR
	if (const FLinkerInstancingContext* InstancingContext = Params.InitializeCell->StreamingContext->GetInstancingContext())
	{
		CellPackageFName = InstancingContext->RemapPackage(Params.InitializeCell->PackageName);
	}
#endif // !WITH_EDITOR

	FString CellPackageName = CellPackageFName.ToString();

#if WITH_EDITOR
	if (Params.PIEInstanceID != INDEX_NONE)
	{
		CellPackageName = UWorld::ConvertToPIEPackageName(CellPackageName, Params.PIEInstanceID);
	}
#endif // WITH_EDITOR

	UPackage* Package = CastChecked<UPackage>(StaticFindObject(UPackage::StaticClass(), nullptr, *CellPackageName, EFindObjectFlags::ExactClass));

	for (FConstPlayerControllerIterator ControllerIt = Params.World->GetPlayerControllerIterator(); ControllerIt; ++ControllerIt)
	{
		if (APlayerController* PlayerActor = ControllerIt->Get())
		{
			PlayerActor->ServerUpdateContainerVisibility(Package, Params.Mode == EMode::Initialize);
		}
	}
}