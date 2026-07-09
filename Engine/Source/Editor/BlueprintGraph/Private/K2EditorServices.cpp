// Copyright Epic Games, Inc. All Rights Reserved.

// Storage for the Kismet-implemented services BlueprintGraph reaches the Blueprint editor
// through. Kismet binds the implementation at its DLL static-init; null until then.

#include "K2EditorServices.h"

static const IK2EditorServices* GK2EditorServices = nullptr;

void SetK2EditorServices(const IK2EditorServices* Services)
{
	GK2EditorServices = Services;
}

const IK2EditorServices* GetK2EditorServices()
{
	return GK2EditorServices;
}
