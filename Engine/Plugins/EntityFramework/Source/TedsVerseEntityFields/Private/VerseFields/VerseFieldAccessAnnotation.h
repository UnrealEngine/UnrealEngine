// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "Misc/ITransactionObjectAnnotation.h"
#include "Misc/Optional.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"

class UObject;

/**
 * Transaction annotation capturing the TEDS Field-row access state for a verse::entity or
 * verse::component value object. Access specifiers are attributes of the owning Verse field,
 * stored on a TEDS Field row that has no UObject, so the standard transaction serializer cannot
 * see them.
 * This annotation captures them when a transaction opens (FactoryTransactionAnnotation)
 * and PostEditUndo replays them.
 */
class FVerseFieldAccessAnnotation : public ITransactionObjectAnnotation
{
public:
	FVerseFieldAccessAnnotation() = default;
	explicit FVerseFieldAccessAnnotation(const UObject& ValueObject);

	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual void Serialize(FArchive& Ar) override;

	void Restore(const UObject& ValueObject) const;

private:
	struct FSnapshot
	{
		TOptional<EVerseAccessLevel> ReadAccess;
		TOptional<EVerseAccessLevel> WriteAccess;
		TOptional<EVerseAccessLevel> ConstructAccess;
		bool bHadVarTag = false;
		bool bHadFinalTag = false;
		bool bValid = false;
	};

	FSnapshot Snapshot;
};

#endif // WITH_EDITOR
