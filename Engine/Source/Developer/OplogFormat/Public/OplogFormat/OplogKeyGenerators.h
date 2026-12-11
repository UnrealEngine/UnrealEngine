// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "OplogFormat/OplogKey.h"
#include "UObject/NameTypes.h"

/**
 * Key listing the generator packages (packages split by an ICookPackageSplitter) that have an OplogEntry. The
 * OplogEntry of each one has an FOplogAttachmentGenerator.
 *
 * Mirrored in C# by OplogKeyGenerators in Engine/Source/Programs/Shared/EpicGames.OplogFormat; change the two together.
 *
 * Schema:
 *   - Generators: Array of str, required. The package names of the generator packages.
 */
class FOplogKeyGenerators : public FOplogKey
{
public:
	static constexpr FUtf8StringView Name = UTF8TEXTVIEW("Cook.Generators");

	TArray<FName> Generators;

	virtual FUtf8StringView GetName() const override
	{
		return Name;
	}
	OPLOGFORMAT_API virtual void Save(FCbWriter& Writer) const override;
	OPLOGFORMAT_API virtual bool TryLoad(FCbObjectView Object) override;
};
