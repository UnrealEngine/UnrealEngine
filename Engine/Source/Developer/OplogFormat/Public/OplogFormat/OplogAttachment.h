// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StringView.h"
#include "Serialization/CompactBinary.h"

class FCbWriter;

/**
 * Base class for the schema of an attachment in a package's OplogEntry in the cooker's oplog. Each subclass is the
 * documentation of its attachment's schema and the shared implementation used by every reader and writer of it
 * (cooker, IoStore, diagnostic commandlets).
 *
 * The OplogEntry is the "op" field of a package's element in the oplog. It is an FCbPackage: a compact binary body
 * plus attachments stored outside of the body. Each attachment is a field in the body, named by the attachment's
 * name, holding an attachment hash that refers to the attachment's compact binary object.
 *
 * Adding a new attachment:
 *   - Create OplogAttachment<Name>.h in Public/OplogFormat, containing FOplogAttachment<Name> : public FOplogAttachment.
 *     Document the schema in the class comment, giving the type of each field and whether it is required or optional.
 *   - Write it from a UE::Cook::ICookArtifact's AppendPackageMetadata by calling
 *     UE::Cook::Artifact::FAppendPackageMetaDataContext::SetAttachment(FName(GetName()), SaveToObject()).
 *     This writes an outlined attachment. It is an interim API; new attachments will be written and read through the
 *     FlexibleAttachment API once it exists, which will require each attachment to declare its expected size.
 *   - Read it with ICookedPackageWriter::GetOplogAttachment(s) and TryLoad.
 *   - Mirror the c++ class to the corresponding C# class and add a sample of it to the tests of both languages.
 *
 * C# implementation:
 *   - Each OplogAttachment also has a C# class, of the same name without the F prefix, in
 *     Engine/Source/Programs/Shared/EpicGames.OplogFormat. The two have to save and load the same schema: change them
 *     together.
 *   - CookOplogFormatTests.cpp and the C# OplogFormatSampleTests check a sample of each against the same saved bytes.
 *
 * Naming:
 *   - Engine attachments are named meta.cook.[<namespace>.]*<name>.
 *   - Project-specific attachments are named meta.<projectname>.[<namespace>.]*<name>.
 *   - Each segment is lowercaserunonwords; segments are separated by '.'.
 *   - "key", "files", "packagedata", "bulkdata" and "packagestoreentry" are reserved names by the oplog and IoStore.
 *   - Grandfathered names that do not follow these rules: meta.packagewriter.packagehashes.
 */
class FOplogAttachment
{
public:
	virtual ~FOplogAttachment() = default;

	/** The attachment's field name in the OplogEntry. Subclasses also expose it as static constexpr Name. */
	virtual FUtf8StringView GetName() const = 0;

	/** Write the attachment's fields into the object that Writer has already begun. */
	virtual void Save(FCbWriter& Writer) const = 0;

	/** Read the attachment from its object. Returns false if any required field is missing or malformed. */
	virtual bool TryLoad(FCbObjectView Object) = 0;

	/** Save the attachment into a standalone object, as expected by FAppendPackageMetaDataContext::SetAttachment. */
	[[nodiscard]] OPLOGFORMAT_API FCbObject SaveToObject() const;
};
