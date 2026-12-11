// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "IO/IoHash.h"
#include "OplogFormat/OplogAttachment.h"
#include "UObject/NameTypes.h"

/**
 * Attachment on the OplogEntry of a generated package (a package created by an ICookPackageSplitter), holding the
 * data about the package that an incremental cook needs to decide whether the package has to be cooked again. Other
 * packages get this data from the AssetRegistry, which has no record of a generated package until it is cooked.
 *
 * Mirrored in C# by OplogAttachmentGenerated in Engine/Source/Programs/Shared/EpicGames.OplogFormat; change the two
 * together.
 *
 * Schema:
 *   - PackageSavedHash: hash, required. Hash of the inputs the generated package was created from.
 *   - ImportedClasses: Array of str, required. The path names of the classes of the objects in the package, sorted
 *     and without the classes that are in the package themselves.
 *   - IsMap: bool, required. Whether the package was created as a map rather than as an asset.
 */
class FOplogAttachmentGenerated : public FOplogAttachment
{
public:
	static constexpr FUtf8StringView Name = UTF8TEXTVIEW("meta.cook.generated");

	FIoHash PackageSavedHash;
	TArray<FName> ImportedClasses;
	bool bIsMap = false;

	virtual FUtf8StringView GetName() const override
	{
		return Name;
	}
	OPLOGFORMAT_API virtual void Save(FCbWriter& Writer) const override;
	OPLOGFORMAT_API virtual bool TryLoad(FCbObjectView Object) override;
};
