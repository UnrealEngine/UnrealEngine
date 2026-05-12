// Copyright Epic Games, Inc. All Rights Reserved.

#include "Engine/AuxiliaryGameInstanceObject.h"

#include "UObject/Package.h"
#include "Slate/SceneViewport.h"

UAuxiliaryGameInstance* UAuxiliaryGameInstance::Make(const TSoftObjectPtr<UWorld>& Asset)
{
	UAuxiliaryGameInstance* Wrapper = NewObject<UAuxiliaryGameInstance>(GetTransientPackage());
	Wrapper->Inner = UE::Engine::FAuxiliaryGameInstance::MakeUnique(Asset);
	if (!Wrapper->Inner)
	{
		return nullptr;
	}
	return Wrapper;
}

UGameInstance* UAuxiliaryGameInstance::GetGameInstance() const
{
	return Inner ? Inner->GetGameInstance() : nullptr;
}

void UAuxiliaryGameInstance::Bind(FSceneViewport& Viewport)
{
	if (Inner)
	{
		Inner->Bind(Viewport);
	}
}

UWorld* UAuxiliaryGameInstance::GetWorld() const
{
	return Inner ? Inner->GetWorld() : nullptr;
}

void UAuxiliaryGameInstance::BeginDestroy()
{
	Inner.Reset();
	Super::BeginDestroy();
}
