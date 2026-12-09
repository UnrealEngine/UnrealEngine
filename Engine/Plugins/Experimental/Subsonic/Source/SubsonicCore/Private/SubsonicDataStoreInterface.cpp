// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicDataStoreInterface.h"

#include "ISubsonicEventRegistry.h"
#include "SubsonicExecutor.h"
#include "SubsonicHandles.h"


namespace UE::Subsonic::Core
{
	const UScriptStruct* ISubsonicDataStoreInterface::GetAudioHandleType() const
	{
		return nullptr;
	}

	void ISubsonicDataStoreInterface::OnCollectionRegistered(const FCollectionHandle& InCollection)
	{
	}

	void ISubsonicDataStoreInterface::OnCollectionUnregistered(const FCollectionHandle& InCollection)
	{
	}

	void ISubsonicDataStoreInterface::OnEventPreExecute(const FSubsonicExecutor& InExecutor, const FEventHandle& InHandle)
	{
	}

	void ISubsonicDataStoreInterface::OnEventPostExecute(const FSubsonicExecutor& InExecutor, const FEventHandle& InHandle)
	{
	}

	void ISubsonicDataStoreInterface::OnExecutorRegistered(const FSubsonicExecutor& InExecutor)
	{
	}

	void ISubsonicDataStoreInterface::OnExecutorUnregistered(const FSubsonicExecutor& InExecutor)
	{
	}

	void ISubsonicDataStoreInterface::Register()
	{
		ISubsonicEventRegistry::GetChecked().OnDataStoreRegistered(*this);
	}

	void ISubsonicDataStoreInterface::Unregister()
	{
		if (ISubsonicEventRegistry* Registry = ISubsonicEventRegistry::Get())
		{
			Registry->OnDataStoreUnregistered(*this);
		}
	}
} // namespace UE::Subsonic::Core