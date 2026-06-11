// Copyright Epic Games, Inc. All Rights Reserved.

#include "Streaming/EntityInitializer.h"
#include "Streaming/EntityStreamingCellInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "UObject/Package.h"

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

	FString CellPackageName = Params.InitializeCell->PackageName.ToString();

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