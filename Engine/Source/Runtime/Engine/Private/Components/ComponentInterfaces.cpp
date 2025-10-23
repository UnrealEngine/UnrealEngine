// Copyright Epic Games, Inc. All Rights Reserved.

#include "Components/ComponentInterfaces.h"
#include "Components/ComponentInterfaceIterator.h"
#include "HAL/IConsoleManager.h"
#include "UnrealEngine.h"

TArray<TComponentInterfaceImplementation<IPrimitiveComponent>> IPrimitiveComponent::Implementers;

void IPrimitiveComponent::AddImplementer(const TComponentInterfaceImplementation<IPrimitiveComponent>& Implementer)
{
	Implementers.Add(Implementer);
}

void IPrimitiveComponent::AddImplementer(const FComponentInterfaceImplementation& Implementer)
{
	AddImplementer(reinterpret_cast<const TComponentInterfaceImplementation<IPrimitiveComponent>&>(Implementer));
}

void IPrimitiveComponent::RemoveImplementer(const UClass* ImplementerClass)
{
	for (TArray<TComponentInterfaceImplementation<IPrimitiveComponent>>::TIterator ImplementerIt(Implementers); ImplementerIt; ++ImplementerIt)
	{
		if (ImplementerIt->Class == ImplementerClass)
		{
			ImplementerIt.RemoveCurrent();
		}
	}
}

TArray<TComponentInterfaceImplementation<IStaticMeshComponent>> IStaticMeshComponent::Implementers;

void IStaticMeshComponent::AddImplementer(const TComponentInterfaceImplementation<IStaticMeshComponent>& Implementer)
{
	Implementers.Add(Implementer);
}

void IStaticMeshComponent::AddImplementer(const FComponentInterfaceImplementation& Implementer)
{
	AddImplementer(reinterpret_cast<const TComponentInterfaceImplementation<IStaticMeshComponent>&>(Implementer));
}

void IStaticMeshComponent::RemoveImplementer(const UClass* ImplementerClass)
{
	for (TArray<TComponentInterfaceImplementation<IStaticMeshComponent>>::TIterator ImplementerIt(Implementers); ImplementerIt; ++ImplementerIt)
	{
		if (ImplementerIt->Class == ImplementerClass)
		{
			ImplementerIt.RemoveCurrent();
		}
	}
}

TArray<TComponentInterfaceImplementation<ISkinnedMeshComponent>> ISkinnedMeshComponent::Implementers;

void ISkinnedMeshComponent::AddImplementer(const TComponentInterfaceImplementation<ISkinnedMeshComponent>& Implementer)
{
	Implementers.Add(Implementer);
}

void ISkinnedMeshComponent::AddImplementer(const FComponentInterfaceImplementation& Implementer)
{
	AddImplementer(reinterpret_cast<const TComponentInterfaceImplementation<ISkinnedMeshComponent>&>(Implementer));
}

void ISkinnedMeshComponent::RemoveImplementer(const UClass* ImplementerClass)
{
	for (TArray<TComponentInterfaceImplementation<ISkinnedMeshComponent>>::TIterator ImplementerIt(Implementers); ImplementerIt; ++ImplementerIt)
	{
		if (ImplementerIt->Class == ImplementerClass)
		{
			ImplementerIt.RemoveCurrent();
		}
	}
}
