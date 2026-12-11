// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "OplogFormat/OplogAttachment.h"
#include "UObject/NameTypes.h"

/**
 * Attachment on the OplogEntry of a generator package, listing the packages it generated in the cook.
 *
 * Mirrored in C# by OplogAttachmentGenerator in Engine/Source/Programs/Shared/EpicGames.OplogFormat; change the two
 * together.
 *
 * Schema:
 *   - GeneratedPackages: Array of str, required. The package names of the generated packages.
 */
class FOplogAttachmentGenerator : public FOplogAttachment
{
public:
	static constexpr FUtf8StringView Name = UTF8TEXTVIEW("meta.cook.generator");

	TArray<FName> GeneratedPackages;

	virtual FUtf8StringView GetName() const override
	{
		return Name;
	}
	OPLOGFORMAT_API virtual void Save(FCbWriter& Writer) const override;
	OPLOGFORMAT_API virtual bool TryLoad(FCbObjectView Object) override;
};
