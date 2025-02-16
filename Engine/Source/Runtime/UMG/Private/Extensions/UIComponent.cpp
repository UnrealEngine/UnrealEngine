// Copyright Epic Games, Inc. All Rights Reserved.

#include "Extensions/UIComponent.h"

#include "CoreGlobals.h"
#include "Components/Widget.h"
#include "Blueprint/UserWidget.h"

void UUIComponent::Initialize(UWidget* Target)
{
	ensure(Target);
	ensure(Owner.IsExplicitlyNull());
	Owner = Target;
	OnInitialize();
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

void UUIComponent::OnInitialize()
{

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