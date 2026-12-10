// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Storage for the GraphEditor-implemented provider seams BlueprintGraph reads node colors and
// context-menu commands through. GraphEditor binds both at its DLL static-init.

#include "K2GraphContextCommands.h"
#include "K2NodeColorProvider.h"
#include "Misc/AssertionMacros.h"

static const IK2NodeColorProvider* GK2NodeColorProvider = nullptr;

void SetK2NodeColorProvider(const IK2NodeColorProvider* Provider)
{
	GK2NodeColorProvider = Provider;
}

const IK2NodeColorProvider& GetK2NodeColorProvider()
{
	check(GK2NodeColorProvider);
	return *GK2NodeColorProvider;
}

static const IK2GraphContextCommands* GK2GraphContextCommands = nullptr;

void SetK2GraphContextCommands(const IK2GraphContextCommands* Provider)
{
	GK2GraphContextCommands = Provider;
}

const IK2GraphContextCommands& GetK2GraphContextCommands()
{
	check(GK2GraphContextCommands);
	return *GK2GraphContextCommands;
}
