// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GrpcCore/GrpcCoreModule.h"
#include "GrpcCore/GrpcExecutionContextInternal.h"
#include "GrpcCore/GrpcTransportRegistry.h"
#include "GrpcCore/Loopback/GrpcLoopbackTransport.h"
#include "Modules/ModuleManager.h"

DEFINE_LOG_CATEGORY(LogGrpcCore);

LLM_DEFINE_TAG(GrpcCore);

// Custom module impl so we can register the loopback transport factory at startup. This mirrors
// how the HTTP module registers its per-platform backend in StartupModule, except the only backend
// here is the in-memory loopback (test-only: selected by name, never the default; the registry skips it
// when no backend name is given). Real backends (e.g. GrpcCoreNghttp2, priority 100) register their
// factories from their own modules/platform extensions without touching GrpcCore.
class FGrpcCoreModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		// Register the loopback transport so unit tests can select it by name ("loopback") with zero setup.
		// It is never picked for a channel that names no backend (FGrpcTransportRegistry::FindFactory skips it):
		// without a test handler its streams are never driven or closed.
		UE::Grpc::FGrpcTransportRegistry::Get().RegisterFactory(UE::Grpc::FGrpcLoopbackTransportFactory::Create());

		// A module restarted without reloading its DLL starts with a working game-thread context.
		UE::Grpc::RestartGameThreadExecutionContext();
	}

	virtual void ShutdownModule() override
	{
		// Registry is a function-local static; it outlives module shutdown order safely. Still,
		// remove our factory so a hot-reload re-register does not duplicate it.
		UE::Grpc::FGrpcTransportRegistry::Get().UnregisterFactory(TEXT("loopback"));

		// Deliver what is still queued for the game thread, then refuse work and unregister the context's
		// ticker, so no completion task (some own a TPromise) is destroyed later at static teardown. Backends
		// (GrpcCoreNghttp2) shut down first: they depend on this module, so they unload before it.
		UE::Grpc::ShutdownGameThreadExecutionContext();
	}
};

IMPLEMENT_MODULE(FGrpcCoreModule, GrpcCore)
