// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"

namespace UE::DisplayCluster::Script
{
	/**
	 * Reports a failure of an nDisplay script function. When called under a script frame (Python, Blueprint, or
	 * ProcessEvent) it raises a script error, which Python turns into a RuntimeError; otherwise it logs an error.
	 * The caller still returns its null/empty/default result.
	 */
	DISPLAYCLUSTERCONFIGURATION_API void RaiseError(const FString& Message);
}
