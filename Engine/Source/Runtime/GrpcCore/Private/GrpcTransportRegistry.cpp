// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GrpcCore/GrpcTransportRegistry.h"
#include "GrpcCore/GrpcCoreModule.h"

namespace UE::Grpc
{
const TCHAR* const FGrpcTransportRegistry::LoopbackBackendName = TEXT("loopback");

FGrpcTransportRegistry& FGrpcTransportRegistry::Get()
{
	// Function-local static: safe to use even before/after module startup ordering.
	static FGrpcTransportRegistry Instance;
	return Instance;
}

void FGrpcTransportRegistry::RegisterFactory(TSharedRef<IGrpcTransportFactory> Factory)
{
	FScopeLock ScopeLock(&Lock);

	const FString Name = Factory->GetBackendName();

	// Replace any existing factory with the same name so re-registration (e.g. hot reload) does not
	// accumulate duplicates.
	for (int32 Index = 0; Index < Factories.Num(); ++Index)
	{
		if (Factories[Index]->GetBackendName() == Name)
		{
			Factories[Index] = Factory;
			return;
		}
	}

	Factories.Add(Factory);
}

void FGrpcTransportRegistry::UnregisterFactory(const FString& BackendName)
{
	FScopeLock ScopeLock(&Lock);
	Factories.RemoveAll([&BackendName](const TSharedRef<IGrpcTransportFactory>& Factory)
	{
		return Factory->GetBackendName() == BackendName;
	});
}

TSharedPtr<IGrpcTransportFactory> FGrpcTransportRegistry::FindFactory(const FString& BackendName) const
{
	FScopeLock ScopeLock(&Lock);

	if (BackendName.IsEmpty())
	{
		// Highest priority wins; ties resolved by registration order (earlier wins). The in-memory loopback is
		// never a default: nothing drives its streams without a test handler, so a call on it would never
		// complete. It stays available by explicit name.
		TSharedPtr<IGrpcTransportFactory> Best;
		int32 BestPriority = MIN_int32;
		for (const TSharedRef<IGrpcTransportFactory>& Factory : Factories)
		{
			if (Factory->GetBackendName() == LoopbackBackendName)
			{
				continue;
			}
			const int32 Priority = Factory->GetPriority();
			if (!Best.IsValid() || Priority > BestPriority)
			{
				Best = Factory;
				BestPriority = Priority;
			}
		}
		return Best;
	}

	for (const TSharedRef<IGrpcTransportFactory>& Factory : Factories)
	{
		if (Factory->GetBackendName() == BackendName)
		{
			return Factory;
		}
	}

	return nullptr;
}

TSharedPtr<IGrpcTransport> FGrpcTransportRegistry::CreateTransport(const FString& BackendName, const FGrpcConnectionPolicy& Policy) const
{
	TSharedPtr<IGrpcTransportFactory> Factory = FindFactory(BackendName);
	if (!Factory.IsValid())
	{
		UE_LOGF(LogGrpcCore, Warning, "No gRPC transport factory registered for backend '%ls'",
			BackendName.IsEmpty() ? TEXT("<default>") : *BackendName);
		return nullptr;
	}
	return Factory->CreateTransport(Policy);
}

bool FGrpcTransportRegistry::HasAnyFactory() const
{
	FScopeLock ScopeLock(&Lock);
	return Factories.Num() > 0;
}
}
