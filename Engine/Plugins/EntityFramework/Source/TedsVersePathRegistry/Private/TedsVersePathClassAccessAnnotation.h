// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Misc/ITransactionObjectAnnotation.h"
#include "Misc/Optional.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"

class UClass;

namespace UE::Editor::DataStorage
{
	/**
	 * Transaction annotation capturing a prefab class's access state, which lives in TEDS where the standard transaction serializer can't
	 * see it. Captured when a transaction opens (FactoryTransactionAnnotation) and put back by PostEditUndo.
	 */
	class FVersePathClassAccessAnnotation : public ITransactionObjectAnnotation
	{
	public:
		FVersePathClassAccessAnnotation();
		explicit FVersePathClassAccessAnnotation(const UClass& Class);
		virtual ~FVersePathClassAccessAnnotation() override;
		FVersePathClassAccessAnnotation(const FVersePathClassAccessAnnotation&) = delete;
		FVersePathClassAccessAnnotation& operator=(const FVersePathClassAccessAnnotation&) = delete;

		/** Annotation as one of these, or nullptr when something else made it. */
		static const FVersePathClassAccessAnnotation* TryGet(const ITransactionObjectAnnotation& Annotation);

		virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
		virtual void Serialize(FArchive& Ar) override;

		void Restore(const UClass& Class) const;

	private:
		// An unset access level means the row had none, so Restore removes it rather than writing a default the editor would then show.
		struct FSnapshot
		{
			FString ClassVersePath;
			TOptional<EVerseAccessLevel> ReadAccess;
			TOptional<EVerseAccessLevel> ConstructAccess;
			TArray<FString> ReadGrantVersePaths;
			TArray<FString> ConstructGrantVersePaths;
			bool bAuthored = false;
			bool bHasRegistryHandle = false;
			bool bValid = false;
		};

		FSnapshot Snapshot;
	};
} // namespace UE::Editor::DataStorage

#endif // WITH_EDITOR
