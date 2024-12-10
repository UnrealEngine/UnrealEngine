// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"

namespace TedsAssetDataHelper
{
	/** Remove all / from the start of InStringToModify */
	FString RemoveSlashFromStart(const FString& InStringToModify);

	/** Remove Last / and successive char from InStringToModify */
	FString RemoveAllFromLastSlash(const FString& InStringToModify);
}
