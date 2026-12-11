// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "OplogFormat/OplogKey.h"
#include "UObject/NameTypes.h"

/**
 * Key listing the packages that were referenced in the cook but could not be cooked.
 *
 * Mirrored in C# by OplogKeyReferencedUncookable in Engine/Source/Programs/Shared/EpicGames.OplogFormat; change the two
 * together.
 *
 * Schema:
 *   - UncookablePackages: Array of str, required. The package names of the uncookable packages.
 */
class FOplogKeyReferencedUncookable : public FOplogKey
{
public:
	static constexpr FUtf8StringView Name = UTF8TEXTVIEW("Cook.ReferencedUncookable");

	TArray<FName> UncookablePackages;

	virtual FUtf8StringView GetName() const override
	{
		return Name;
	}
	OPLOGFORMAT_API virtual void Save(FCbWriter& Writer) const override;
	OPLOGFORMAT_API virtual bool TryLoad(FCbObjectView Object) override;
};
