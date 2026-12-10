// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "MassCharacterTypes.h"
#include "Templates/TypeHash.h"

#include "MassCharacterAttachmentTypes.generated.h"

/**
 * A mesh game code attaches to client character bodies at runtime, registered through UMassCharacterSubsystem::RegisterAttachmentSet.
 * The parent index refers to a mesh in the resolved body description.
 */
USTRUCT()
struct FMassCharacterISKMAttachmentEntry
{
	GENERATED_BODY()

	/** The attached mesh. AttachSocketName names a socket or bone on the parent entry. AttachParentMeshIndex must stay INDEX_NONE. */
	UPROPERTY()
	FMassCharacterISKMMeshEntry Mesh;

	/** Index of the parent mesh in the resolved body description. */
	UPROPERTY()
	int32 BaseParentEntryIndex = 0;
};

/** Identifies a registered attachment set for the life of its world. The default value means no set. */
USTRUCT()
struct FMassCharacterAttachmentSetId
{
	GENERATED_BODY()

	FMassCharacterAttachmentSetId() = default;

	explicit FMassCharacterAttachmentSetId(const uint32 InValue)
		: Value(InValue)
	{
	}

	bool IsValid() const
	{
		return Value != 0;
	}

	uint32 GetValue() const
	{
		return Value;
	}

	bool operator==(const FMassCharacterAttachmentSetId& Other) const
	{
		return Value == Other.Value;
	}

	bool operator!=(const FMassCharacterAttachmentSetId& Other) const
	{
		return Value != Other.Value;
	}

	friend uint32 GetTypeHash(const FMassCharacterAttachmentSetId& Id)
	{
		return GetTypeHash(Id.Value);
	}

private:
	UPROPERTY()
	uint32 Value = 0;
};

USTRUCT()
struct FMassCharacterRegisteredAttachmentSet
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FMassCharacterISKMAttachmentEntry> Entries;
};

namespace UE::MassCharacters
{
	/** What UMassCharacterSubsystem::BindVisualization did. */
	enum class EBindResult : uint8
	{
		/** Nothing bindable: local visualization is disabled, there is no visualization component yet, or the key is null or has no desc.
		 *  The entity keeps its current desc, if it has one. */
		Skipped,
		/** The entity was already bound to the desc for its key and set. */
		AlreadyBound,
		/** The entity renders the desc for its key and set. */
		Bound,
		/** The key and set cannot combine, so the entity renders its body desc with no attachments. */
		FellBackToBody,
		/** The body or set desc has no components yet. The entity keeps its current visualization, or binds its body without one,
		 *  and a later bind attaches the set. */
		AttachmentPending,
		/** The handler is preparing the body. A later bind retries while the entity keeps its current visualization. */
		BodyPending,
	};
}
