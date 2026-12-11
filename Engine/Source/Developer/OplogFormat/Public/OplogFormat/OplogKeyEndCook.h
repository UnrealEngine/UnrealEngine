// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "IO/IoHash.h"
#include "OplogFormat/OplogKey.h"
#include "Serialization/CompactBinary.h"

/**
 * Key written at the end of the cook, listing the cook's files that do not belong to a package and the cook's
 * metadata chunks.
 *
 * Unlike the keys written through AppendOp, its fields are stored directly in its OplogEntry rather than in an
 * attachment in the OplogEntry's "value" field.
 *
 * AutomationTool reads the files of this key in C# with EndCookOplogEntry in
 * Engine/Source/Programs/AutomationTool/Scripts/Oplog/OplogEntry.cs; change the two together.
 *
 * Schema:
 *   - files: Array of object, optional. The cook's files that do not belong to a package. Each element:
 *     - id: ObjectId, required. The chunk id of the file.
 *     - data: BinaryAttachment or Hash, required. The hash of the file's contents. A zero Hash for a file that is
 *       stored on disk rather than in the oplog's storage.
 *     - serverpath: str, required. The path of the file on the machine that cooked it.
 *     - clientpath: str, required. The path of the file as the runtime requests it.
 *   - meta: Array of object, required. The cook's metadata chunks. Each element:
 *     - id: ObjectId, required. The chunk id of the metadata.
 *     - name: str, required. The name of the metadata, e.g. ScriptObjects.
 *     - data: BinaryAttachment, required. The hash of the metadata's contents.
 */
class FOplogKeyEndCook : public FOplogKey
{
public:
	static constexpr FUtf8StringView Name = UTF8TEXTVIEW("EndCook");

	struct FFile
	{
		FString ServerPath;
		FString ClientPath;
		FIoHash Data;
		FCbObjectId Id;
	};

	struct FMeta
	{
		FString Name;
		FIoHash Data;
		FCbObjectId Id;
	};

	TArray<FFile> Files;
	TArray<FMeta> Meta;

	virtual FUtf8StringView GetName() const override
	{
		return Name;
	}
	OPLOGFORMAT_API virtual void Save(FCbWriter& Writer) const override;
	OPLOGFORMAT_API virtual bool TryLoad(FCbObjectView Object) override;
};
