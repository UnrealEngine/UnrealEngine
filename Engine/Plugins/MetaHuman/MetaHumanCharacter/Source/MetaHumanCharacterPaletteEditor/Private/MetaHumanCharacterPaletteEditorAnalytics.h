// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/NotNull.h"

class UMetaHumanCollection;
class UMetaHumanInstance;

namespace UE::MetaHuman::Analytics
{
	/** Recorded when a new MetaHuman Collection asset is created */
	void RecordCreateCollectionEvent(TNotNull<const UMetaHumanCollection*> InCollection);

	/** Recorded when a new MetaHuman Instance asset is created */
	void RecordCreateInstanceEvent(TNotNull<const UMetaHumanCollection*> InCollection, TNotNull<const UMetaHumanInstance*> InInstance);

	/** Recorded when a Collection is built via the Collection editor's Apply / Rebuild buttons */
	void RecordBuildCollectionEvent(TNotNull<const UMetaHumanCollection*> InCollection);

	/** Recorded when a Collection asset is opened for editing */
	void RecordOpenCollectionEditorEvent(TNotNull<const UMetaHumanCollection*> InCollection);

	/** Recorded when an Instance asset is opened for editing */
	void RecordOpenInstanceEditorEvent(TNotNull<const UMetaHumanCollection*> InCollection, TNotNull<const UMetaHumanInstance*> InInstance);
}
