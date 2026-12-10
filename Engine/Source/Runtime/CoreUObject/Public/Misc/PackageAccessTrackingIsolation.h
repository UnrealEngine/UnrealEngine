// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ContainersFwd.h"
#include "CoreTypes.h"
#include "Misc/Optional.h"
#include "Misc/PackageAccessTracking.h"

class UObject;

#if UE_WITH_PACKAGE_ACCESS_TRACKING

namespace PackageAccessTracking_Private
{
	/** Records nothing while broadcasting a change of objects outside the package whose dependencies this thread records. */
	class FForeignObjectChangeListenerScope
	{
	public:
		UE_NONCOPYABLE(FForeignObjectChangeListenerScope);

		COREUOBJECT_API explicit FForeignObjectChangeListenerScope(const UObject* ChangedObject);
		/** For reinstancing notifications: records nothing unless one of the old or new objects is in the recording package. */
		COREUOBJECT_API explicit FForeignObjectChangeListenerScope(const TMap<UObject*, UObject*>& OldToNewObjects);

	private:
		TOptional<FPackageAccessRefScope> ResetScope;
	};
}

/** ChangedObjects is a const UObject* or a TMap<UObject*, UObject*> of old to new objects. */
#define UE_TRACK_REFERENCING_FOREIGN_CHANGE_LISTENERS_SCOPED(ChangedObjects) 	PackageAccessTracking_Private::FForeignObjectChangeListenerScope ANONYMOUS_VARIABLE(ForeignChangeListeners_)(ChangedObjects);

#else

#define UE_TRACK_REFERENCING_FOREIGN_CHANGE_LISTENERS_SCOPED(ChangedObjects)

#endif // UE_WITH_PACKAGE_ACCESS_TRACKING
