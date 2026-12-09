// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "UObject/Interface.h"

#include "SubsonicDataStoreInterface.generated.h"

#define UE_API SUBSONICCORE_API

class UScriptStruct;

namespace UE::Subsonic::Core
{
	// Forward Declarations
	struct FCollectionHandle;
	struct FEventHandle;
	struct FSubsonicExecutor;

	// Interface for every data store: a per-device system that holds the state Subsonic actions address, and hears
	// when collections and executors register and when events execute.
	UINTERFACE(MinimalAPI, BlueprintType, meta = (DisplayName = "Subsonic Data Store Interface", CannotImplementInterfaceInBlueprint))
	class USubsonicDataStoreInterface : public UInterface
	{
		GENERATED_BODY()
	};

	class ISubsonicDataStoreInterface : public IInterface
	{
		GENERATED_BODY()

	public:
		// The handle type this store keys its objects by (see SubsonicDataStoreHandle.h), or null for a store that holds no
		// addressable objects of its own. No two stores return the same type. Base implementation returns null.
		UE_API virtual const UScriptStruct* GetAudioHandleType() const;

		UE_API virtual void OnCollectionRegistered(const FCollectionHandle& InCollection);
		UE_API virtual void OnCollectionUnregistered(const FCollectionHandle& InCollection);

		UE_API virtual void OnEventPreExecute(const FSubsonicExecutor& InExecutor, const FEventHandle& InHandle);
		UE_API virtual void OnEventPostExecute(const FSubsonicExecutor& InExecutor, const FEventHandle& InHandle);

		UE_API virtual void OnExecutorRegistered(const FSubsonicExecutor& InExecutor);
		UE_API virtual void OnExecutorUnregistered(const FSubsonicExecutor& InExecutor);

	protected:
		UE_API virtual void Register();
		UE_API virtual void Unregister();
	};
} // namespace UE::Subsonic::Core

#undef UE_API // SUBSONICCORE_API