// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

class UObject;
struct FAssetData;

class FAssetVerseScopeUtils
{
public:
	/** Returns true if object marked as public */
	static UNREALED_API bool IsPublic(const UObject* InObject);

	/** Returns true if asset marked as public */
	static UNREALED_API bool IsPublic(const FAssetData& InAssetData);

	/** Sets/Unsets asset as public related to cross plugin references. Returns true if modified. */
	static UNREALED_API bool SetPublic(const UObject* InObject, const bool bPublic);

	/** Returns true if object marked as Epic internal */
	static UNREALED_API bool IsEpicInternal(const UObject* InObject);

	/** Returns true if asset marked as Epic internal */
	static UNREALED_API bool IsEpicInternal(const FAssetData& InAssetData);

	/** Sets/Unsets asset as Epic internal related to cross plugin references. Returns true if modified. */
	static UNREALED_API bool SetEpicInternal(const UObject* InObject, const bool bInternal);
};