// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GrpcCoreNghttp2/GrpcCoreNghttp2Module.h"
#include "GrpcCore/GrpcTransportRegistry.h"
#include "Nghttp2/Nghttp2TransportFactory.h"
#include "Nghttp2/Nghttp2Common.h"
#include "Modules/ModuleManager.h"
#include "Threading/GrpcTransportThread.h"

DEFINE_LOG_CATEGORY(LogGrpcNghttp2);

// Custom module impl that registers the nghttp2 transport factory at startup, exactly like
// FGrpcCoreModule registers the loopback factory and like the HTTP module registers its per-platform
// backend. GrpcCore is NOT modified: the real backend simply registers a higher-priority factory
// (priority 100 > loopback's 0) so a channel that names no explicit backend selects "nghttp2".
//
// The factory's CreateTransport(const FGrpcConnectionPolicy&) builds an FNghttp2Transport whose
// connections use the real FSocketByteTransport (FSocket + OpenSSL/ALPN "h2"); tests substitute an
// in-memory byte transport via FNghttp2Transport::SetByteTransportFactory.
class FGrpcCoreNghttp2Module : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		using namespace UE::Grpc::Nghttp2;
		// Load Sockets (and SSL) now, from this module's startup on the game thread: the module manager then unloads
		// them after this module (modules loaded during StartupModule get an earlier load order), so they outlive
		// every transport thread loop (which holds a raw ISocketSubsystem pointer and polls sockets). It also means a
		// transport created off the game thread never has to first-load them there; the GameThread-mode fallback for
		// that case (WouldFirstLoadTransportModulesOffGameThread) stays as a defense but is now rarely reachable.
		FModuleManager::Get().LoadModuleChecked(TEXT("Sockets"));
#if WITH_SSL
		FModuleManager::Get().LoadModuleChecked(TEXT("SSL"));
#endif
		UE::Grpc::FGrpcTransportRegistry::Get().RegisterFactory(FNghttp2TransportFactory::Create());
		// A module restarted without reloading its DLL may start transport threads again.
		FGrpcTransportThread::AllowNewThreads();
	}

	virtual void ShutdownModule() override
	{
		// Mirror FGrpcCoreModule: the registry is a function-local static that outlives module shutdown
		// order safely; we still remove our factory so a hot-reload re-register does not duplicate it.
		UE::Grpc::FGrpcTransportRegistry::Get().UnregisterFactory(TEXT("nghttp2"));

		// TransportThread mode (design "Lifetime and races", module shutdown): refuse new transport threads,
		// stop the running one (its stop hooks close every live stream with Unavailable on the thread; commands
		// refused from then on take their dropped paths), wait for its loop to exit, then drain the game-thread
		// completion queue so those closes reach their calls now. GrpcCore unloads after this module and shuts
		// the game-thread context down for good.
		// ShutdownForModule logs its own timeout warning.
		if (!UE::Grpc::Nghttp2::FGrpcTransportThread::ShutdownForModule(5.0))
		{
			// Leak the callbacks rather than free them under a session that may still be running.
			return;
		}

		// Barrier: wait for the loop of every transport thread to exit (including an instance released on its own
		// thread, parked until this wait joins it, and an instance still referenced by a TransportThread-mode
		// transport that outlives this module). A running loop runs module code, including nghttp2 sessions
		// that use the client callbacks. Waits on the loops, not on instance destruction: a live channel may hold
		// the thread object long after its loop exited.
		if (!UE::Grpc::Nghttp2::FGrpcTransportThread::WaitForAllLoopsFinished(5.0))
		{
			UE_LOGF(LogGrpcNghttp2, Warning, "gRPC transport thread loop still running after 5 s at module shutdown; leaking the nghttp2 client callbacks");
			return;
		}

		// Free the process-wide nghttp2 client callbacks built lazily by FNghttp2Connection. Safe while sessions
		// still exist: nghttp2_session_client_new3 copies the callbacks into each session (nghttp2.h,
		// nghttp2_session_client_new: "The all members of |callbacks| are copied to |*session_ptr|").
		UE::Grpc::Nghttp2::ReleaseClientCallbacks();
	}
};

IMPLEMENT_MODULE(FGrpcCoreNghttp2Module, GrpcCoreNghttp2)
