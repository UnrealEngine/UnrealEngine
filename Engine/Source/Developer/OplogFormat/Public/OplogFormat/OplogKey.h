// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StringView.h"
#include "Serialization/CompactBinary.h"

class FCbWriter;

/**
 * Base class for the schema of a key in the cooker's oplog: an oplog element that holds data for the entire cook
 * rather than for one package. Each subclass is the documentation of its key's schema and the shared implementation
 * used by every reader and writer of it (cooker, IoStore, diagnostic commandlets).
 *
 * Where the key is:
 *   - Each element in the oplog has two top-level fields, "key" and "op". That top-level "key" field is unrelated to
 *     FOplogKey despite the name.
 *   - The "op" field is the OplogEntry, an FCbPackage: a compact binary body plus attachments stored outside of the
 *     body.
 *   - The FOplogKey's name is the value of the field named "key" inside the OplogEntry. Package OplogEntries use the
 *     same field to hold their package name.
 *
 * Adding a new key:
 *   - Create OplogKey<Name>.h in Public/OplogFormat, containing FOplogKey<Name> : public FOplogKey. Document the
 *     schema in the class comment, giving the type of each field and whether it is required or optional.
 *   - Write it from a UE::Cook::ICookArtifact's StoreDataInOplog by calling
 *     UE::Cook::Artifact::FStoreDataInOplogContext::AppendOp(FName(GetName()), SaveToObject()). The saved object is
 *     stored as an attachment in the OplogEntry's "value" field.
 *   - Read it with ICookedPackageWriter::TryGetOplogEntry and TryLoad.
 *   - Mirror the c++ class to the corresponding C# class and add a sample of it to the tests of both languages.
 *
 * C# implementation:
 *   - Each OplogKey also has a C# class, of the same name without the F prefix, in
 *     Engine/Source/Programs/Shared/EpicGames.OplogFormat. The two have to save and load the same schema: change them
 *     together.
 *   - CookOplogFormatTests.cpp and the C# OplogFormatSampleTests check a sample of each against the same saved bytes.
 *
 * Naming:
 *   - Engine keys are named Cook.[<Namespace>.]*<Name>.
 *   - Project-specific keys are named <ProjectName>.[<Namespace>.]*<Name>.
 *   - Each segment is CamelCase; segments are separated by '.'.
 *   - Names beginning with '/' are reserved for package names.
 *   - Grandfathered names that do not follow these rules: EndCook, ReferencedSet, Engine.SelectorClassHierarchy.
 */
class FOplogKey
{
public:
	virtual ~FOplogKey() = default;

	/** The value of the OplogEntry's "key" field. Subclasses also expose it as static constexpr Name. */
	virtual FUtf8StringView GetName() const = 0;

	/** Write the key's fields into the object that Writer has already begun. */
	virtual void Save(FCbWriter& Writer) const = 0;

	/** Read the key from its object. Returns false if any required field is missing or malformed. */
	virtual bool TryLoad(FCbObjectView Object) = 0;

	/** Save the key into a standalone object, as expected by FStoreDataInOplogContext::AppendOp. */
	[[nodiscard]] OPLOGFORMAT_API FCbObject SaveToObject() const;
};
