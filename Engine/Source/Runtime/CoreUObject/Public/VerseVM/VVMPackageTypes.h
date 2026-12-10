// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ScriptMacros.h"

#include "VVMPackageTypes.generated.h"

UENUM()
enum class EVersePackageScope : uint8
{
	PublicAPI,    // Created by Epic and only public definitions will be visible to public users
	InternalAPI,  // Created by Epic and is entirely hidden from public users
	PublicUser,   // Created by a public user
	InternalUser, // Created by an Epic internal user
};

UENUM()
enum class EVersePackageType : uint8
{
	VNI,              // A package associated with a C++ module
	Content,          // A package associated with a plugin
	PublishedContent, // A package associated with the published content of a plugin
	Assets            // A package associated with the reflected binary assets of a plugin
};

/// This mirrors `uLang::EPackageRole`.
UENUM()
enum class EVersePackageRole : uint8
{
	Source,
	External,
	GeneralCompatConstraint,
	PersistenceCompatConstraint,
	PersistenceSoftCompatConstraint
};

// Default accessibility for Verse modules created by asset reflection.
// Does not include <public> to avoid unintentionally exposing assets.
UENUM()
enum class EVersePackageAssetAccessSpecifier : uint8
{
	Private,      // Accessible to the containing plugin's Verse path
	EpicInternal, // Accessible to any Epic-authored package
};

static inline TOptional<EVersePackageType> ToVersePackageType(const FStringView String)
{
	if (String == TEXT("VNI"))
	{
		return {EVersePackageType::VNI};
	}
	else if (String == TEXT("Content"))
	{
		return {EVersePackageType::Content};
	}
	else if (String == TEXT("PublishedContent"))
	{
		return {EVersePackageType::PublishedContent};
	}
	else if (String == TEXT("Assets"))
	{
		return {EVersePackageType::Assets};
	}
	else
	{
		return {};
	}
}