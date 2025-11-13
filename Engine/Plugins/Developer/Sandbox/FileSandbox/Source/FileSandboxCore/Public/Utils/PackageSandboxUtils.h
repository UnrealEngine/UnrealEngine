// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"

class FName;

namespace UE::FileSandboxCore
{
void PurgePackages(const TArray<FName>& InPackageNames);

void HotReloadPackages(const TArray<FName>& InPackageNames);
}
