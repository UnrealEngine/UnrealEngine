// Copyright Epic Games, Inc. All Rights Reserved.

#include "Windows/NetworkServiceDiscoveryWindows.h"
#include "NetworkServiceDiscoveryModule.h"
#include "Async/Async.h"

#if WITH_WINDOWS_DNSSD

#include "Windows/AllowWindowsPlatformTypes.h"
#include <windns.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include "Windows/HideWindowsPlatformTypes.h"

// ============================================================================
//  Dynamic loading of dnsapi.dll
// ============================================================================

// Function pointer typedefs matching the dnsapi.dll exports we use
typedef PDNS_SERVICE_INSTANCE (WINAPI* FnDnsServiceConstructInstance)(
	PCWSTR pServiceName, PCWSTR pHostName, PIP4_ADDRESS pIp4, PIP6_ADDRESS pIp6,
	WORD wPort, WORD wPriority, WORD wWeight, DWORD dwPropertiesCount,
	PCWSTR* keys, PCWSTR* values);
typedef VOID (WINAPI* FnDnsServiceFreeInstance)(PDNS_SERVICE_INSTANCE pInstance);
typedef DWORD (WINAPI* FnDnsServiceRegister)(PDNS_SERVICE_REGISTER_REQUEST pRequest, PDNS_SERVICE_CANCEL pCancel);
typedef DWORD (WINAPI* FnDnsServiceDeRegister)(PDNS_SERVICE_REGISTER_REQUEST pRequest, PDNS_SERVICE_CANCEL pCancel);
typedef DWORD (WINAPI* FnDnsServiceRegisterCancel)(PDNS_SERVICE_CANCEL pCancelHandle);
typedef DWORD (WINAPI* FnDnsServiceBrowse)(PDNS_SERVICE_BROWSE_REQUEST pRequest, PDNS_SERVICE_CANCEL pCancel);
typedef DWORD (WINAPI* FnDnsServiceBrowseCancel)(PDNS_SERVICE_CANCEL pCancelHandle);
typedef DWORD (WINAPI* FnDnsServiceResolve)(PDNS_SERVICE_RESOLVE_REQUEST pRequest, PDNS_SERVICE_CANCEL pCancel);
typedef DWORD (WINAPI* FnDnsServiceResolveCancel)(PDNS_SERVICE_CANCEL pCancelHandle);
typedef VOID (WINAPI* FnDnsRecordListFree)(PDNS_RECORD pRecordList, DNS_FREE_TYPE FreeType);

// Static function pointers — populated by LoadDnsApi()
static FnDnsServiceConstructInstance  pDnsServiceConstructInstance  = nullptr;
static FnDnsServiceFreeInstance       pDnsServiceFreeInstance       = nullptr;
static FnDnsServiceRegister           pDnsServiceRegister           = nullptr;
static FnDnsServiceDeRegister         pDnsServiceDeRegister         = nullptr;
static FnDnsServiceRegisterCancel     pDnsServiceRegisterCancel     = nullptr;
static FnDnsServiceBrowse             pDnsServiceBrowse             = nullptr;
static FnDnsServiceBrowseCancel       pDnsServiceBrowseCancel       = nullptr;
static FnDnsServiceResolve            pDnsServiceResolve            = nullptr;
static FnDnsServiceResolveCancel      pDnsServiceResolveCancel      = nullptr;
static FnDnsRecordListFree            pDnsRecordListFree            = nullptr;

bool FNetworkServiceDiscoveryWindows::bDnsApiLoaded = false;

bool FNetworkServiceDiscoveryWindows::LoadDnsApi()
{
	static bool bAttempted = false;
	if (bAttempted)
	{
		return bDnsApiLoaded;
	}
	bAttempted = true;

	HMODULE hDnsApi = LoadLibraryW(L"dnsapi.dll");
	if (!hDnsApi)
	{
		UE_LOG(LogNetworkServiceDiscovery, Warning, TEXT("Windows: Failed to load dnsapi.dll — DNS-SD will not be available"));
		return false;
	}

	#define NSD_LOAD_FUNC(Name) \
		__pragma(warning(suppress: 4191)) /* FARPROC to typed function pointer cast is expected */ \
		p##Name = reinterpret_cast<Fn##Name>(GetProcAddress(hDnsApi, #Name)); \
		if (!p##Name) \
		{ \
			UE_LOG(LogNetworkServiceDiscovery, Warning, TEXT("Windows: dnsapi.dll missing export '%s' — DNS-SD will not be available"), TEXT(#Name)); \
			FreeLibrary(hDnsApi); \
			return false; \
		}

	NSD_LOAD_FUNC(DnsServiceConstructInstance);
	NSD_LOAD_FUNC(DnsServiceFreeInstance);
	NSD_LOAD_FUNC(DnsServiceRegister);
	NSD_LOAD_FUNC(DnsServiceDeRegister);
	NSD_LOAD_FUNC(DnsServiceRegisterCancel);
	NSD_LOAD_FUNC(DnsServiceBrowse);
	NSD_LOAD_FUNC(DnsServiceBrowseCancel);
	NSD_LOAD_FUNC(DnsServiceResolve);
	NSD_LOAD_FUNC(DnsServiceResolveCancel);
	NSD_LOAD_FUNC(DnsRecordListFree);

	#undef NSD_LOAD_FUNC

	// Intentionally never FreeLibrary — the DLL must stay loaded for the
	// lifetime of the process since async callbacks reference its code.
	bDnsApiLoaded = true;
	UE_LOG(LogNetworkServiceDiscovery, Log, TEXT("Windows: dnsapi.dll loaded successfully"));
	return true;
}

/** Re-browse interval in seconds for detecting service removals */
static constexpr float ReBrowseIntervalSeconds = 5.0f;

// ============================================================================
//  Helpers
// ============================================================================

static FString BuildInstanceName(const FString& ServiceName, const FString& ServiceType)
{
	FString CleanType = ServiceType;
	CleanType.RemoveFromEnd(TEXT("."));
	return FString::Printf(TEXT("%s.%s.local"), *ServiceName, *CleanType);
}

// ============================================================================
//  Callback context structs
// ============================================================================

/** Context for register/deregister callbacks — captures the alive flag at call-site time.
 *  For register calls, ServiceName + Generation identify the registration so the callback
 *  can store the actual DNS_SERVICE_INSTANCE (which may have a different name due to mDNS
 *  conflict resolution). Stale callbacks (from a cancelled/replaced registration) are
 *  detected by generation mismatch and ignored.
 *  For deregister calls, ServiceInstanceToFree holds the DNS_SERVICE_INSTANCE* to free
 *  once the async deregistration completes (must not be freed before the callback). */
struct FRegisterContext
{
	FNetworkServiceDiscoveryWindows* Self;
	TSharedPtr<TAtomic<bool>> AliveFlag;
	FString ServiceName;
	uint64 Generation = 0;
	PDNS_SERVICE_INSTANCE ServiceInstanceToFree = nullptr;
	bool bIsDeregister = false;
};

/** Context for browse callbacks — captures the alive flag at call-site time.
 *  Ref-counted via TSharedPtr: the caller holds one ref (BrowseCallbackContext member)
 *  and a heap-allocated TSharedPtr copy is passed as the PVOID context to the Windows API.
 *  The callback extracts and copies the shared pointer, then deletes the heap wrapper.
 *  This ensures the context stays alive regardless of whether DnsServiceBrowseCancel
 *  triggers a final callback or not — whichever side releases last frees the memory. */
struct FBrowseContext
{
	FNetworkServiceDiscoveryWindows* Self;
	TSharedPtr<TAtomic<bool>> AliveFlag;
};

// ============================================================================
//  File-static callbacks
// ============================================================================

static void WINAPI NSD_RegisterCallback(DWORD Status, PVOID Context, PDNS_SERVICE_INSTANCE pInstance)
{
	FRegisterContext* Ctx = static_cast<FRegisterContext*>(Context);
	FNetworkServiceDiscoveryWindows* Self = Ctx->Self;
	TSharedPtr<TAtomic<bool>> AliveFlag = Ctx->AliveFlag;
	FString ServiceName = MoveTemp(Ctx->ServiceName);
	uint64 Generation = Ctx->Generation;

	// For deregister calls, free the service instance now that deregistration is complete.
	// This must be deferred until the callback because DnsServiceDeRegister is async —
	// freeing the instance before deregistration completes leaves a ghost service on the
	// network, causing name conflicts (e.g. "MyService (2)") on re-registration.
	bool bIsDeregister = Ctx->bIsDeregister;
	if (Ctx->ServiceInstanceToFree)
	{
		pDnsServiceFreeInstance(Ctx->ServiceInstanceToFree);
	}
	delete Ctx;

	if (bIsDeregister)
	{
		// Deregister completion — the system may provide a pInstance copy, free it if present.
		// Don't store it or broadcast OnServiceRegistered.
		if (pInstance)
		{
			pDnsServiceFreeInstance(pInstance);
		}
		return;
	}

	if (Status == ERROR_SUCCESS)
	{
		FNetworkServiceInfo Info;
		if (pInstance && pInstance->pszInstanceName)
		{
			Info.ServiceName = FString(pInstance->pszInstanceName);
			Info.Port = pInstance->wPort;
		}
		Info.bIsResolved = true;

		UE_LOG(LogNetworkServiceDiscovery, Log, TEXT("Windows: Service registered '%s'"), *Info.ServiceName);

		// Store the callback's DNS_SERVICE_INSTANCE as ActualInstance — it has the real
		// registered name (which may differ from what we requested due to mDNS conflict
		// resolution). DnsServiceDeRegister needs this actual-name instance to work.
		// Generation check prevents stale callbacks from overwriting a newer registration.
		// We own pInstance and must free it if we can't store it.
		AsyncTask(ENamedThreads::GameThread, [Self, AliveFlag, ServiceName, Generation, Info, pInstance]()
		{
			if (AliveFlag->Load())
			{
				bool bStored = false;
				if (!ServiceName.IsEmpty())
				{
					auto* Reg = Self->Registrations.Find(ServiceName);
					if (Reg && Reg->Generation == Generation)
					{
						// This callback matches the current registration — store the actual instance
						if (Reg->OriginalInstance)
						{
							pDnsServiceFreeInstance(static_cast<PDNS_SERVICE_INSTANCE>(Reg->OriginalInstance));
							Reg->OriginalInstance = nullptr;
						}
						Reg->ActualInstance = pInstance;
						bStored = true;
					}
				}
				if (!bStored && pInstance)
				{
					// Stale callback or registration already removed — free the instance
					pDnsServiceFreeInstance(pInstance);
				}
				Self->OnServiceRegisteredDelegate.Broadcast(Info);
			}
			else if (pInstance)
			{
				pDnsServiceFreeInstance(pInstance);
			}
		});
	}
	else
	{
		FString ErrorMsg = FString::Printf(TEXT("Windows: Registration failed with error %u"), Status);
		UE_LOG(LogNetworkServiceDiscovery, Error, TEXT("%s"), *ErrorMsg);

		AsyncTask(ENamedThreads::GameThread, [Self, AliveFlag, ErrorMsg]()
		{
			if (AliveFlag->Load()) { Self->OnDiscoveryErrorDelegate.Broadcast(ErrorMsg); }
		});
	}
}

static void WINAPI NSD_BrowseCallback(DWORD Status, PVOID Context, PDNS_RECORD pDnsRecord)
{
	// Extract the shared pointer from the heap wrapper — this bumps the ref count so the
	// FBrowseContext stays alive for the duration of this callback even if the caller
	// (StopDiscovery/OnReBrowseTick) has already released its ref.
	TSharedPtr<FBrowseContext>* pSharedCtx = static_cast<TSharedPtr<FBrowseContext>*>(Context);
	TSharedPtr<FBrowseContext> Ctx = *pSharedCtx;
	delete pSharedCtx;

	FNetworkServiceDiscoveryWindows* Self = Ctx->Self;
	TSharedPtr<TAtomic<bool>> AliveFlag = Ctx->AliveFlag;

	if (Status != ERROR_SUCCESS || !pDnsRecord)
	{
		if (Status != ERROR_SUCCESS && Status != ERROR_CANCELLED)
		{
			FString ErrorMsg = FString::Printf(TEXT("Windows: Browse callback error %u"), Status);
			UE_LOG(LogNetworkServiceDiscovery, Warning, TEXT("%s"), *ErrorMsg);

			AsyncTask(ENamedThreads::GameThread, [Self, AliveFlag, ErrorMsg]()
			{
				if (AliveFlag->Load()) { Self->OnDiscoveryErrorDelegate.Broadcast(ErrorMsg); }
			});
		}
		return;
	}

	// Walk the DNS record list — PTR records point to service instance names
	TArray<FNetworkServiceInfo> FoundServices;
	for (PDNS_RECORD pRecord = pDnsRecord; pRecord != nullptr; pRecord = pRecord->pNext)
	{
		if (pRecord->wType == DNS_TYPE_PTR && pRecord->Data.PTR.pNameHost)
		{
			FNetworkServiceInfo Info;
			Info.ServiceName = FString(pRecord->Data.PTR.pNameHost);
			FoundServices.Add(Info);

			UE_LOG(LogNetworkServiceDiscovery, Verbose, TEXT("Windows: Browse found '%s'"), *Info.ServiceName);
		}
	}

	pDnsRecordListFree(pDnsRecord, DnsFreeRecordList);

	AsyncTask(ENamedThreads::GameThread, [Self, AliveFlag, FoundServices]()
	{
		if (!AliveFlag->Load()) { return; }
		// Track which services were seen in this cycle for removal detection
		for (const FNetworkServiceInfo& Info : FoundServices)
		{
			Self->CurrentBrowseCycleServices.Add(Info.ServiceName);

			bool bAlreadyKnown = false;
			{
				FScopeLock Lock(&Self->ServicesLock);
				for (const FNetworkServiceInfo& Existing : Self->DiscoveredServices)
				{
					if (Existing.ServiceName == Info.ServiceName)
					{
						bAlreadyKnown = true;
						break;
					}
				}
				if (!bAlreadyKnown)
				{
					Self->DiscoveredServices.Add(Info);
				}
			}

			if (!bAlreadyKnown)
			{
				Self->OnServiceFoundDelegate.Broadcast(Info);
			}
		}
	});
}

/** Context for resolve callbacks — carries the owner and the heap-allocated query name */
struct FResolveContext
{
	FNetworkServiceDiscoveryWindows* Self;
	TSharedPtr<TAtomic<bool>> AliveFlag;
	WCHAR* QueryNameBuf;
	PDNS_SERVICE_CANCEL CancelHandle;
};

static void WINAPI NSD_ResolveCallback(DWORD Status, PVOID Context, PDNS_SERVICE_INSTANCE pInstance)
{
	FResolveContext* Ctx = static_cast<FResolveContext*>(Context);
	FNetworkServiceDiscoveryWindows* Self = Ctx->Self;
	TSharedPtr<TAtomic<bool>> AliveFlag = Ctx->AliveFlag;

	// Always clean up context resources regardless of object lifetime
	delete[] Ctx->QueryNameBuf;
	if (AliveFlag->Load())
	{
		FScopeLock Lock(&Self->ResolveLock);
		Self->PendingResolveCancels.Remove(Ctx->CancelHandle);
	}
	delete Ctx->CancelHandle;
	delete Ctx;

	if (Status != ERROR_SUCCESS || !pInstance)
	{
		if (Status != ERROR_SUCCESS && Status != ERROR_CANCELLED)
		{
			FString ErrorMsg = FString::Printf(TEXT("Windows: Resolve failed with error %u"), Status);
			UE_LOG(LogNetworkServiceDiscovery, Warning, TEXT("%s"), *ErrorMsg);

			AsyncTask(ENamedThreads::GameThread, [Self, AliveFlag, ErrorMsg]()
			{
				if (AliveFlag->Load()) { Self->OnDiscoveryErrorDelegate.Broadcast(ErrorMsg); }
			});
		}
		return;
	}

	FNetworkServiceInfo Info;
	Info.ServiceName = pInstance->pszInstanceName ? FString(pInstance->pszInstanceName) : FString();
	Info.HostName = pInstance->pszHostName ? FString(pInstance->pszHostName) : FString();
	Info.Port = pInstance->wPort;
	Info.bIsResolved = true;

	if (pInstance->ip4Address)
	{
		IN_ADDR Addr;
		Addr.S_un.S_addr = *pInstance->ip4Address;
		WCHAR AddrStr[INET_ADDRSTRLEN];
		InetNtopW(AF_INET, &Addr, AddrStr, INET_ADDRSTRLEN);
		Info.Address = FString(AddrStr);
	}
	else if (pInstance->ip6Address)
	{
		WCHAR AddrStr[INET6_ADDRSTRLEN];
		InetNtopW(AF_INET6, pInstance->ip6Address, AddrStr, INET6_ADDRSTRLEN);
		Info.Address = FString(AddrStr);
	}

	for (DWORD i = 0; i < pInstance->dwPropertyCount; i++)
	{
		if (pInstance->keys[i])
		{
			FString Key = FString(pInstance->keys[i]);
			FString Value = pInstance->values[i] ? FString(pInstance->values[i]) : FString();
			Info.TxtRecord.Add(Key, Value);
		}
	}

	UE_LOG(LogNetworkServiceDiscovery, Log, TEXT("Windows: Resolved '%s' -> %s:%d"), *Info.ServiceName, *Info.Address, Info.Port);

	AsyncTask(ENamedThreads::GameThread, [Self, AliveFlag, Info]()
	{
		if (!AliveFlag->Load()) { return; }
		{
			FScopeLock Lock(&Self->ServicesLock);
			for (FNetworkServiceInfo& Existing : Self->DiscoveredServices)
			{
				if (Existing.ServiceName == Info.ServiceName)
				{
					Existing = Info;
					break;
				}
			}
		}
		Self->OnServiceResolvedDelegate.Broadcast(Info);
	});
}

// ============================================================================
//  Construction / Destruction
// ============================================================================

FNetworkServiceDiscoveryWindows::FNetworkServiceDiscoveryWindows()
{
}

FNetworkServiceDiscoveryWindows::~FNetworkServiceDiscoveryWindows()
{
	// Signal all async callbacks that this object is no longer valid
	bIsAlive->Store(false);

	UnregisterService(FString());
	StopDiscovery();

	// Cancel any pending resolves — callbacks may still fire but will
	// see bIsAlive==false and skip accessing this object
	FScopeLock Lock(&ResolveLock);
	for (void* Handle : PendingResolveCancels)
	{
		pDnsServiceResolveCancel(static_cast<PDNS_SERVICE_CANCEL>(Handle));
		// Don't delete here — the cancel triggers the callback which handles cleanup
	}
	PendingResolveCancels.Empty();
}

// ============================================================================
//  Service Registration
// ============================================================================

bool FNetworkServiceDiscoveryWindows::RegisterService(const FString& ServiceName, const FString& ServiceType, int32 Port, const TMap<FString, FString>& TxtRecord)
{
	UnregisterService(ServiceName);

	FString InstanceName = BuildInstanceName(ServiceName, ServiceType);
	FString HostName = FString::Printf(TEXT("%s.local"), FPlatformProcess::ComputerName());

	// Build TXT record arrays — FStrings own the data, pointer arrays are views for the API
	TArray<FString> TxtKeyStrings;
	TArray<FString> TxtValueStrings;
	for (const auto& Pair : TxtRecord)
	{
		TxtKeyStrings.Add(Pair.Key);
		TxtValueStrings.Add(Pair.Value);
	}

	TArray<PCWSTR> TxtKeyPtrs;
	TArray<PCWSTR> TxtValuePtrs;
	for (int32 i = 0; i < TxtKeyStrings.Num(); i++)
	{
		TxtKeyPtrs.Add(*TxtKeyStrings[i]);
		TxtValuePtrs.Add(*TxtValueStrings[i]);
	}

	PDNS_SERVICE_INSTANCE pInstance = pDnsServiceConstructInstance(
		*InstanceName,
		*HostName,
		nullptr,    // IPv4 — let the system determine
		nullptr,    // IPv6
		(WORD)Port,
		0,          // priority
		0,          // weight
		(DWORD)TxtKeyPtrs.Num(),
		TxtKeyPtrs.GetData(),
		TxtValuePtrs.GetData()
	);

	if (!pInstance)
	{
		UE_LOG(LogNetworkServiceDiscovery, Error, TEXT("Windows: DnsServiceConstructInstance failed"));
		return false;
	}

	PDNS_SERVICE_CANCEL pCancel = new DNS_SERVICE_CANCEL;
	FMemory::Memzero(pCancel, sizeof(DNS_SERVICE_CANCEL));

	DNS_SERVICE_REGISTER_REQUEST Request;
	FMemory::Memzero(&Request, sizeof(Request));
	Request.Version = DNS_QUERY_REQUEST_VERSION1;
	Request.InterfaceIndex = 0;
	Request.pServiceInstance = pInstance;
	Request.pRegisterCompletionCallback = &NSD_RegisterCallback;
	Request.unicastEnabled = false;

	++RegistrationGeneration;

	FRegisterContext* RegCtx = new FRegisterContext;
	RegCtx->Self = this;
	RegCtx->AliveFlag = bIsAlive;
	RegCtx->ServiceName = ServiceName;
	RegCtx->Generation = RegistrationGeneration;
	Request.pQueryContext = RegCtx;

	DWORD Result = pDnsServiceRegister(&Request, pCancel);

	if (Result != DNS_REQUEST_PENDING && Result != ERROR_SUCCESS)
	{
		UE_LOG(LogNetworkServiceDiscovery, Error, TEXT("Windows: DnsServiceRegister failed with error %u"), Result);
		pDnsServiceFreeInstance(pInstance);
		delete pCancel;
		delete RegCtx;
		return false;
	}

	FRegistration Reg;
	Reg.OriginalInstance = pInstance;
	Reg.ActualInstance = nullptr;
	Reg.CancelHandle = pCancel;
	Reg.ServiceName = ServiceName;
	Reg.Generation = RegistrationGeneration;
	Registrations.Add(ServiceName, Reg);

	UE_LOG(LogNetworkServiceDiscovery, Log, TEXT("Windows: Registering service '%s' on port %d"), *InstanceName, Port);
	return true;
}

void FNetworkServiceDiscoveryWindows::UnregisterService(const FString& ServiceName)
{
	auto DeregisterOne = [this](FRegistration& Reg)
	{
		if (Reg.ActualInstance)
		{
			// Case A: Registration completed — deregister with the actual instance (correct name).
			// DnsServiceDeRegister matches by instance name, so we must use the instance from
			// the callback which has the real registered name (possibly renamed by conflict resolution).
			DNS_SERVICE_REGISTER_REQUEST Request;
			FMemory::Memzero(&Request, sizeof(Request));
			Request.Version = DNS_QUERY_REQUEST_VERSION1;
			Request.InterfaceIndex = 0;
			Request.pServiceInstance = static_cast<PDNS_SERVICE_INSTANCE>(Reg.ActualInstance);
			Request.pRegisterCompletionCallback = &NSD_RegisterCallback;

			FRegisterContext* DeregCtx = new FRegisterContext;
			DeregCtx->Self = this;
			DeregCtx->AliveFlag = bIsAlive;
			DeregCtx->ServiceInstanceToFree = static_cast<PDNS_SERVICE_INSTANCE>(Reg.ActualInstance);
			DeregCtx->bIsDeregister = true;
			Request.pQueryContext = DeregCtx;

			pDnsServiceDeRegister(&Request, nullptr);
			// Don't free the instance here — DnsServiceDeRegister is async.
			// The callback will free it once deregistration actually completes.
			Reg.ActualInstance = nullptr;
		}
		else if (Reg.OriginalInstance)
		{
			// Case B: Registration still pending — cancel by handle (no name needed).
			// DnsServiceRegisterCancel uses the cancel handle to identify the registration,
			// so it works regardless of what name the system would have assigned.
			if (Reg.CancelHandle)
			{
				pDnsServiceRegisterCancel(static_cast<PDNS_SERVICE_CANCEL>(Reg.CancelHandle));
			}
			pDnsServiceFreeInstance(static_cast<PDNS_SERVICE_INSTANCE>(Reg.OriginalInstance));
			Reg.OriginalInstance = nullptr;
			// Zero the generation so the pending callback (if it still fires) sees a
			// mismatch and discards its pInstance instead of storing it.
			Reg.Generation = 0;
		}
		if (Reg.CancelHandle)
		{
			delete static_cast<PDNS_SERVICE_CANCEL>(Reg.CancelHandle);
			Reg.CancelHandle = nullptr;
		}
	};

	if (ServiceName.IsEmpty())
	{
		for (auto& Pair : Registrations)
		{
			DeregisterOne(Pair.Value);
		}
		Registrations.Empty();
	}
	else
	{
		FRegistration* Found = Registrations.Find(ServiceName);
		if (Found)
		{
			DeregisterOne(*Found);
			Registrations.Remove(ServiceName);
		}
	}
}

bool FNetworkServiceDiscoveryWindows::IsServiceRegistered(const FString& ServiceName) const
{
	if (ServiceName.IsEmpty())
	{
		return Registrations.Num() > 0;
	}
	return Registrations.Contains(ServiceName);
}

// ============================================================================
//  Service Discovery (Browse)
// ============================================================================

bool FNetworkServiceDiscoveryWindows::StartDiscovery(const FString& ServiceType)
{
	StopDiscovery();

	BrowseServiceType = ServiceType;

	// Build query name: "_unrealremote._tcp.local" — stored as member to keep alive for async browse
	FString CleanType = ServiceType;
	CleanType.RemoveFromEnd(TEXT("."));
	BrowseQueryName = FString::Printf(TEXT("%s.local"), *CleanType);

	PDNS_SERVICE_CANCEL pCancel = new DNS_SERVICE_CANCEL;
	FMemory::Memzero(pCancel, sizeof(DNS_SERVICE_CANCEL));

	DNS_SERVICE_BROWSE_REQUEST Request;
	FMemory::Memzero(&Request, sizeof(Request));
	Request.Version = DNS_QUERY_REQUEST_VERSION1;
	Request.InterfaceIndex = 0;
	Request.QueryName = const_cast<PWSTR>(*BrowseQueryName);
	Request.pBrowseCallback = &NSD_BrowseCallback;

	TSharedPtr<FBrowseContext> BrowseCtx = MakeShared<FBrowseContext>();
	BrowseCtx->Self = this;
	BrowseCtx->AliveFlag = bIsAlive;
	Request.pQueryContext = new TSharedPtr<FBrowseContext>(BrowseCtx);

	DWORD Result = pDnsServiceBrowse(&Request, pCancel);

	if (Result != DNS_REQUEST_PENDING && Result != ERROR_SUCCESS)
	{
		UE_LOG(LogNetworkServiceDiscovery, Error, TEXT("Windows: DnsServiceBrowse failed with error %u"), Result);
		delete pCancel;
		delete static_cast<TSharedPtr<FBrowseContext>*>(Request.pQueryContext);
		return false;
	}

	BrowseCancelHandle = pCancel;
	BrowseCallbackContext = BrowseCtx;
	bIsDiscovering = true;

	// Start periodic re-browse to detect service removals
	// (Windows DnsServiceBrowse does not notify when services disappear)
	ReBrowseTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
		TEXT("NetworkServiceDiscoveryReBrowse"),
		ReBrowseIntervalSeconds,
		[this](float DeltaTime) { return OnReBrowseTick(DeltaTime); });

	UE_LOG(LogNetworkServiceDiscovery, Log, TEXT("Windows: Started browsing for '%s'"), *BrowseQueryName);
	return true;
}

void FNetworkServiceDiscoveryWindows::StopDiscovery()
{
	if (ReBrowseTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(ReBrowseTickerHandle);
		ReBrowseTickerHandle.Reset();
	}

	if (BrowseCancelHandle)
	{
		pDnsServiceBrowseCancel(static_cast<PDNS_SERVICE_CANCEL>(BrowseCancelHandle));
		delete static_cast<PDNS_SERVICE_CANCEL>(BrowseCancelHandle);
		BrowseCancelHandle = nullptr;
	}
	BrowseCallbackContext.Reset();
	bIsDiscovering = false;
	BrowseServiceType.Empty();
	BrowseQueryName.Empty();
	CurrentBrowseCycleServices.Empty();
	PreviousBrowseCycleServices.Empty();
	bFirstBrowseCycleComplete = false;

	FScopeLock Lock(&ServicesLock);
	DiscoveredServices.Empty();
}

bool FNetworkServiceDiscoveryWindows::IsDiscovering() const
{
	return bIsDiscovering;
}

bool FNetworkServiceDiscoveryWindows::OnReBrowseTick(float DeltaTime)
{
	if (!bIsDiscovering || BrowseServiceType.IsEmpty())
	{
		return true; // keep ticking
	}

	// Swap: the current cycle becomes the previous, start a fresh current set.
	// The previous set contains all services seen in the last completed browse cycle.
	PreviousBrowseCycleServices = MoveTemp(CurrentBrowseCycleServices);
	CurrentBrowseCycleServices.Empty();

	// Only diff after the first full cycle has completed — skip the very first tick
	// where PreviousBrowseCycleServices would be empty and cause false removals.
	if (bFirstBrowseCycleComplete)
	{
		TArray<FNetworkServiceInfo> LostServices;
		{
			FScopeLock Lock(&ServicesLock);
			for (int32 i = DiscoveredServices.Num() - 1; i >= 0; --i)
			{
				if (!PreviousBrowseCycleServices.Contains(DiscoveredServices[i].ServiceName))
				{
					LostServices.Add(DiscoveredServices[i]);
					DiscoveredServices.RemoveAtSwap(i);
				}
			}
		}

		for (const FNetworkServiceInfo& Lost : LostServices)
		{
			UE_LOG(LogNetworkServiceDiscovery, Log, TEXT("Windows: Service lost '%s' (not seen in re-browse)"), *Lost.ServiceName);
			OnServiceLostDelegate.Broadcast(Lost);
		}
	}
	else
	{
		bFirstBrowseCycleComplete = true;
	}

	// Issue a new browse — results will populate CurrentBrowseCycleServices via the callback
	if (BrowseCancelHandle)
	{
		pDnsServiceBrowseCancel(static_cast<PDNS_SERVICE_CANCEL>(BrowseCancelHandle));
		delete static_cast<PDNS_SERVICE_CANCEL>(BrowseCancelHandle);
		BrowseCancelHandle = nullptr;
	}
	BrowseCallbackContext.Reset();

	PDNS_SERVICE_CANCEL pCancel = new DNS_SERVICE_CANCEL;
	FMemory::Memzero(pCancel, sizeof(DNS_SERVICE_CANCEL));

	TSharedPtr<FBrowseContext> BrowseCtx = MakeShared<FBrowseContext>();
	BrowseCtx->Self = this;
	BrowseCtx->AliveFlag = bIsAlive;

	DNS_SERVICE_BROWSE_REQUEST Request;
	FMemory::Memzero(&Request, sizeof(Request));
	Request.Version = DNS_QUERY_REQUEST_VERSION1;
	Request.InterfaceIndex = 0;
	Request.QueryName = const_cast<PWSTR>(*BrowseQueryName);
	Request.pBrowseCallback = &NSD_BrowseCallback;
	Request.pQueryContext = new TSharedPtr<FBrowseContext>(BrowseCtx);

	DWORD Result = pDnsServiceBrowse(&Request, pCancel);
	if (Result == DNS_REQUEST_PENDING || Result == ERROR_SUCCESS)
	{
		BrowseCancelHandle = pCancel;
		BrowseCallbackContext = BrowseCtx;
	}
	else
	{
		delete pCancel;
		delete static_cast<TSharedPtr<FBrowseContext>*>(Request.pQueryContext);
	}

	return true; // keep ticking
}

// ============================================================================
//  Service Resolution
// ============================================================================

void FNetworkServiceDiscoveryWindows::ResolveService(const FNetworkServiceInfo& Service)
{
	// Allocate the query name on the heap — DnsServiceResolve stores the pointer
	// for the async operation's lifetime. Freed in the resolve callback via FResolveContext.
	WCHAR* QueryNameBuf = new WCHAR[Service.ServiceName.Len() + 1];
	FCString::Strncpy(QueryNameBuf, *Service.ServiceName, Service.ServiceName.Len() + 1);

	PDNS_SERVICE_CANCEL pCancel = new DNS_SERVICE_CANCEL;
	FMemory::Memzero(pCancel, sizeof(DNS_SERVICE_CANCEL));

	{
		FScopeLock Lock(&ResolveLock);
		PendingResolveCancels.Add(pCancel);
	}

	FResolveContext* Ctx = new FResolveContext;
	Ctx->Self = this;
	Ctx->AliveFlag = bIsAlive;
	Ctx->QueryNameBuf = QueryNameBuf;
	Ctx->CancelHandle = pCancel;

	DNS_SERVICE_RESOLVE_REQUEST Request;
	FMemory::Memzero(&Request, sizeof(Request));
	Request.Version = DNS_QUERY_REQUEST_VERSION1;
	Request.InterfaceIndex = 0;
	Request.QueryName = QueryNameBuf;
	Request.pResolveCompletionCallback = &NSD_ResolveCallback;
	Request.pQueryContext = Ctx;

	DWORD Result = pDnsServiceResolve(&Request, pCancel);

	if (Result != DNS_REQUEST_PENDING && Result != ERROR_SUCCESS)
	{
		UE_LOG(LogNetworkServiceDiscovery, Error, TEXT("Windows: DnsServiceResolve failed with error %u"), Result);

		FScopeLock Lock(&ResolveLock);
		PendingResolveCancels.Remove(pCancel);
		delete pCancel;
		delete[] QueryNameBuf;
		delete Ctx;
	}
}

TArray<FNetworkServiceInfo> FNetworkServiceDiscoveryWindows::GetDiscoveredServices() const
{
	FScopeLock Lock(&ServicesLock);
	return DiscoveredServices;
}

#endif // WITH_WINDOWS_DNSSD
