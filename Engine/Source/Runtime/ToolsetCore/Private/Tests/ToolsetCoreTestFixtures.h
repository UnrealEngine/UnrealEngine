// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"

#include "ToolsetCore/ToolsetProvider.h"

#include "ToolsetCoreTestFixtures.generated.h"

// A provider with no tools. The specs exercise the registration helper against a fake registrar,
// so nothing here ever bakes or dispatches. Declared unconditionally because UHT rejects a UCLASS
// inside a preprocessor block; it has no out-of-line members, so nothing is left unlinked.
UCLASS(Hidden)
class UToolsetCoreTestProvider : public UObject, public IToolsetProvider
{
	GENERATED_BODY()
};
