// Copyright Epic Games, Inc. All Rights Reserved.

#include "Extensions/UIComponent.h"

#include "CoreGlobals.h"
#include "Components/Widget.h"
#include "Blueprint/UserWidget.h"
//#include "UMGPrivate.h"

bool UUIComponent::Initialize(UWidget* Target)
{
	ensure(Target);
	Owner = Target;
	const bool Result = OnInitialize();

	if (!Result)
	{
		Owner = nullptr;
	}

	return Result;
}

void UUIComponent::PreConstruct(bool bIsDesignTime)
{
	OnPreConstruct(bIsDesignTime);
}


void UUIComponent::Construct()
{
	OnConstruct();
}

void UUIComponent::Destruct()
{
	OnDestruct();
}

TWeakObjectPtr<UWidget> UUIComponent::GetOwner() const
{
	return Owner;
}

bool UUIComponent::OnInitialize()
{
	return true;
}

void UUIComponent::OnPreConstruct(bool bIsDesignTime)
{

}

void UUIComponent::OnConstruct()
{

}

void UUIComponent::OnDestruct()
{

}