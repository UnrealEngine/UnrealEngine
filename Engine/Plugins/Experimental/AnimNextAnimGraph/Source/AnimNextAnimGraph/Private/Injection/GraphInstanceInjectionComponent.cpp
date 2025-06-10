// Copyright Epic Games, Inc. All Rights Reserved.

#include "GraphInstanceInjectionComponent.h"
#include "Graph/AnimNextGraphInstance.h"

FGraphInstanceInjectionComponent::FGraphInstanceInjectionComponent()
	: FUAFGraphInstanceComponent()
	, InjectionInfo(GetGraphInstance())
{
}

