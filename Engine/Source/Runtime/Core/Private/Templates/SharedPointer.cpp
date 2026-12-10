// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Templates/SharedPointer.h"

// Closed code acquires references in open code and undoes successful acquisitions on abort.
// Releases from closed code are deferred until commit.
namespace SharedPointerInternals::Private
{
	void AddSharedReferenceClosed(TReferenceControllerBase<ESPMode::ThreadSafe>* Controller)
	{
		UE_AUTORTFM_OPEN
		{
			Controller->AddSharedReference();
		};

		UE_AUTORTFM_ONABORT(Controller)
		{
			Controller->ReleaseSharedReference();
		};
	}

	bool ConditionallyAddSharedReferenceClosed(TReferenceControllerBase<ESPMode::ThreadSafe>* Controller)
	{
		bool bSucceeded = false;

		UE_AUTORTFM_OPEN
		{
			bSucceeded = Controller->ConditionallyAddSharedReference();
		};

		if (bSucceeded)
		{
			UE_AUTORTFM_ONABORT(Controller)
			{
				Controller->ReleaseSharedReference();
			};
		}

		return bSucceeded;
	}

	void ReleaseSharedReferenceClosed(TReferenceControllerBase<ESPMode::ThreadSafe>* Controller)
	{
		UE_AUTORTFM_ONCOMMIT(Controller)
		{
			Controller->ReleaseSharedReference();
		};
	}

	void AddWeakReferenceClosed(TReferenceControllerBase<ESPMode::ThreadSafe>* Controller)
	{
		UE_AUTORTFM_OPEN
		{
			Controller->AddWeakReference();
		};

		UE_AUTORTFM_ONABORT(Controller)
		{
			Controller->ReleaseWeakReference();
		};
	}

	void ReleaseWeakReferenceClosed(TReferenceControllerBase<ESPMode::ThreadSafe>* Controller)
	{
		UE_AUTORTFM_ONCOMMIT(Controller)
		{
			Controller->ReleaseWeakReference();
		};
	}
}

#if DO_CHECK

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
void UE::Core::Private::OnNullSharedPtrDereference()
{
	FDebug::AssertFailed("IsValid()", __FILE__, __LINE__, PLATFORM_RETURN_ADDRESS(), TEXT("Attempting to dereference a null shared pointer."));
}

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
void UE::Core::Private::OnNullSharedPtrToSharedRef()
{
	FDebug::AssertFailed("IsValid()", __FILE__, __LINE__, PLATFORM_RETURN_ADDRESS(), TEXT("Attempting to create a shared reference from a null shared pointer. Shared references are never allowed to be null. Consider using TSharedPtr instead."));
}

#endif // DO_CHECK
