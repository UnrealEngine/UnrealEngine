// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ByteTransport/FSocketByteTransport.h"

#include "GrpcCoreNghttp2/GrpcCoreNghttp2Module.h"

#include "AddressInfoTypes.h"
#include "IPAddress.h"
#include "SocketSubsystem.h"
#include "SocketTypes.h"
#include "Sockets.h"

#include "Algo/AnyOf.h"
#include "Containers/StringConv.h"
#include "HAL/PlatformTime.h"
#include "HAL/CriticalSection.h"
#include "Misc/Base64.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Misc/Timespan.h"
#include "SslModule.h"
#if WITH_SSL
#include "Interfaces/ISslCertificateManager.h"
#else
#include "GenericPlatform/GenericPlatformProperties.h"
#endif

#ifndef GRPC_NGHTTP2_EXPLICIT_VERIFY_TIME
#define GRPC_NGHTTP2_EXPLICIT_VERIFY_TIME 0
#endif
#if GRPC_NGHTTP2_EXPLICIT_VERIFY_TIME
#include "GrpcNghttp2PlatformTls.h"
#endif

#define UI UI_ST
#include "SslIncludes.h" // include instead of <openssl/...>; see the header
THIRD_PARTY_INCLUDES_START
#include <openssl/x509v3.h>
THIRD_PARTY_INCLUDES_END
#undef UI

namespace UE::Grpc::Nghttp2
{

// The ALPN protocol we advertise and require: "h2" only (wire form: 1-byte length 0x02 + "h2").
static const uint8 GAlpnH2[] = { 0x02, 'h', '2' };

////////////////////////////////////////////////////////////////////////////////
// Per-connection TLS context: use the engine SSL roots when available, or its bundle search paths.

#if !WITH_SSL
static void AddBundledRoots(SSL_CTX* Context)
{
	struct FBundledRoots
	{
		TArray<X509*> Certificates;

		FBundledRoots()
		{
			// Match FSslCertificateManager::BuildRootCertificateArray in Online/SSL/Private/SslCertificateManager.cpp.
			const FString PerPlatformBundle = FString::Printf(TEXT("Certificates/%s/cacert.pem"), ANSI_TO_TCHAR(FPlatformProperties::IniPlatformName()));
			const FString SearchPaths[] = {
				FPaths::ProjectContentDir() + PerPlatformBundle,
				FPaths::ProjectContentDir() + TEXT("Certificates/cacert.pem"),
				FPaths::EngineContentDir() + TEXT("Certificates/ThirdParty/cacert.pem")
			};
			for (const FString& Path : SearchPaths)
			{
				if (FPaths::FileExists(Path))
				{
					TArray<uint8> Bytes;
					if (FFileHelper::LoadFileToArray(Bytes, *Path))
					{
						BIO* Bundle = BIO_new_mem_buf(Bytes.GetData(), Bytes.Num());
						if (Bundle != nullptr)
						{
							while (X509* Cert = PEM_read_bio_X509(Bundle, nullptr, nullptr, nullptr))
							{
								Certificates.Add(Cert);
							}
							BIO_free(Bundle);
							ERR_clear_error(); // End of PEM bundle.
						}
					}
					break;
				}
			}
		}

		~FBundledRoots()
		{
			for (X509* Cert : Certificates)
			{
				X509_free(Cert);
			}
		}
	};
	static const FBundledRoots Roots;
	for (X509* Cert : Roots.Certificates)
	{
		X509_STORE_add_cert(SSL_CTX_get_cert_store(Context), Cert);
	}
	ERR_clear_error(); // Duplicate roots are harmless.
}
#endif

// TLS 1.2 suites: ECDHE key exchange with an AEAD cipher only.
static const char* const GTls12CipherList =
	"ECDHE-ECDSA-AES128-GCM-SHA256:ECDHE-RSA-AES128-GCM-SHA256:"
	"ECDHE-ECDSA-AES256-GCM-SHA384:ECDHE-RSA-AES256-GCM-SHA384:"
	"ECDHE-ECDSA-CHACHA20-POLY1305:ECDHE-RSA-CHACHA20-POLY1305";

int FSocketByteTransport::VerifyCertificateCallback(int PreverifyOk, ::x509_store_ctx_st* StoreContext)
{
	// Mirrors the engine HTTP stack (CurlHttp.cpp SslCertVerify): only a certificate OpenSSL accepted is checked
	// further, and a rejection by the certificate manager fails the handshake. Run once, for the leaf (depth 0):
	// OpenSSL verifies from the root down, so the whole chain is built and checked by then, and the manager hashes
	// that whole chain on each call.
	if (PreverifyOk != 1 || X509_STORE_CTX_get_error_depth(StoreContext) != 0)
	{
		return PreverifyOk;
	}
	SSL* Ssl = static_cast<SSL*>(X509_STORE_CTX_get_ex_data(StoreContext, SSL_get_ex_data_X509_STORE_CTX_idx()));
	const FSocketByteTransport* Self = Ssl != nullptr ? static_cast<const FSocketByteTransport*>(SSL_get_app_data(Ssl)) : nullptr;
	if (Self == nullptr)
	{
		X509_STORE_CTX_set_error(StoreContext, X509_V_ERR_APPLICATION_VERIFICATION);
		return 0; // not one of our handshakes: refuse rather than skip the engine checks
	}
	++Self->VerifyCallbackCount;
#if WITH_SSL
	// The SSL module was loaded on the game thread before any transport could run (FNghttp2Transport::Create),
	// so this only reads the existing singleton (FSslModule::Get loads modules only when it is missing).
	if (!FSslModule::Get().GetCertificateManager().VerifySslCertificates(StoreContext, Self->Host))
	{
		Self->bCertificateRejected = true;
		UE_LOGF(LogGrpcNghttp2, Log, "TLS certificate for '%ls' rejected by the engine certificate manager (pinned keys or verify delegate)", *Self->Host);
		return 0;
	}
#endif
	return 1;
}

ssl_ctx_st* FSocketByteTransport::CreateContext() const
{
	static const bool bOpenSslInitialized = OPENSSL_init_ssl(OPENSSL_INIT_NO_ATEXIT, nullptr) == 1;
	if (!bOpenSslInitialized)
	{
		UE_LOGF(LogGrpcNghttp2, Error, "OpenSSL initialization failed");
		return nullptr;
	}

	SSL_CTX* Context = SSL_CTX_new(TLS_client_method());
	if (Context == nullptr)
	{
		return nullptr;
	}
	// TLS 1.2 or later (gRPC requires it for HTTP/2), no TLS compression (CRIME), and for TLS 1.2 only AEAD
	// suites with forward secrecy (RFC 7540 9.2.2 forbids the CBC suites for HTTP/2). TLS 1.3 suites stay the
	// OpenSSL defaults (all AEAD).
	if (SSL_CTX_set_min_proto_version(Context, TLS1_2_VERSION) != 1 ||
		SSL_CTX_set_cipher_list(Context, GTls12CipherList) != 1)
	{
		UE_LOGF(LogGrpcNghttp2, Error, "TLS context configuration (minimum TLS 1.2, AEAD cipher list) failed: openssl error 0x%lx",
			static_cast<unsigned long>(ERR_peek_last_error()));
		ERR_clear_error();
		SSL_CTX_free(Context);
		return nullptr;
	}
	// No renegotiation (RFC 7540 9.2.1): the policy SPKI pin is only checked after the first handshake.
	SSL_CTX_set_options(Context, SSL_OP_NO_COMPRESSION | SSL_OP_NO_RENEGOTIATION);
	// OpenSSL checks the chain, the host name (SSL_set1_host) and validity; VerifyCertificateCallback adds the
	// engine certificate manager's checks (pinned keys, FSslCertificateDelegates) on top.
	SSL_CTX_set_verify(Context, SSL_VERIFY_PEER, &FSocketByteTransport::VerifyCertificateCallback);
#if WITH_SSL
	FSslModule::Get().GetCertificateManager().AddCertificatesToSslContext(Context);
#else
	AddBundledRoots(Context);
#endif

#if GRPC_NGHTTP2_EXPLICIT_VERIFY_TIME
	int64 VerifyTime;
	if (!GrpcNghttp2GetTlsVerifyTime(VerifyTime))
	{
		VerifyTime = FDateTime::UtcNow().ToUnixTimestamp();
	}
	X509_VERIFY_PARAM_set_time(SSL_CTX_get0_param(Context), static_cast<time_t>(VerifyTime));
#endif

	if (!Policy.TrustedCaCertificatesPem.IsEmpty())
	{
		FTCHARToUTF8 Pem(*Policy.TrustedCaCertificatesPem);
		BIO* PemBio = BIO_new_mem_buf(Pem.Get(), Pem.Length());
		int32 Added = 0;
		if (PemBio != nullptr)
		{
			while (X509* Cert = PEM_read_bio_X509(PemBio, nullptr, nullptr, nullptr))
			{
				if (X509_STORE_add_cert(SSL_CTX_get_cert_store(Context), Cert) == 1)
				{
					++Added;
				}
				X509_free(Cert);
			}
			BIO_free(PemBio);
		}
		ERR_clear_error(); // PEM_read_bio_X509 reports EOF as an error.
		if (Added == 0)
		{
			SSL_CTX_free(Context);
			return nullptr;
		}
	}
	if (sk_X509_OBJECT_num(X509_STORE_get0_objects(SSL_CTX_get_cert_store(Context))) == 0)
	{
		UE_LOGF(LogGrpcNghttp2, Error, "TLS context has no trusted roots");
		SSL_CTX_free(Context);
		return nullptr;
	}
	return Context;
}

////////////////////////////////////////////////////////////////////////////////
// Custom BIO bridging OpenSSL plaintext I/O <-> non-blocking FSocket (Peer.inl Ssl_BioWrite/Read).

static BIO_METHOD* GetOrCreateBioMethod()
{
	// Built once for the process (never freed, like before). A function-local static initializer is thread-safe:
	// handshakes run on the game thread and on the transport thread.
	static BIO_METHOD* const GBioMethod = []() -> BIO_METHOD*
	{
		const int32 BioId = BIO_get_new_index() | BIO_TYPE_SOURCE_SINK;
		BIO_METHOD* Method = BIO_meth_new(BioId, "GrpcNghttp2BIO");
		if (Method != nullptr)
		{
			BIO_meth_set_write_ex(Method, &FSocketByteTransport::BioWrite);
			BIO_meth_set_read_ex(Method, &FSocketByteTransport::BioRead);
			BIO_meth_set_ctrl(Method, &FSocketByteTransport::BioCtrl);
		}
		return Method;
	}();
	return GBioMethod;
}

int FSocketByteTransport::BioWrite(bio_st* Bio, const char* Data, size_t Size, size_t* BytesWritten)
{
	*BytesWritten = 0;
	BIO_clear_retry_flags(Bio);

	auto* Self = static_cast<FSocketByteTransport*>(BIO_get_data(Bio));
	int32 Sent = 0;
	bool bWouldBlock = false;
	if (!Self->SocketSend(reinterpret_cast<const uint8*>(Data), int32(Size), Sent, bWouldBlock))
	{
		if (bWouldBlock)
		{
			BIO_set_retry_write(Bio);
			return 0;
		}
		return -1;
	}

	*BytesWritten = size_t(Sent);
	return 1;
}

int FSocketByteTransport::BioRead(bio_st* Bio, char* Data, size_t Size, size_t* BytesRead)
{
	*BytesRead = 0;
	BIO_clear_retry_flags(Bio);

	auto* Self = static_cast<FSocketByteTransport*>(BIO_get_data(Bio));
	int32 Read = 0;
	bool bWouldBlock = false;
	bool bClosed = false;
	if (!Self->SocketRecv(reinterpret_cast<uint8*>(Data), int32(Size), Read, bWouldBlock, bClosed))
	{
		if (bWouldBlock)
		{
			BIO_set_retry_read(Bio);
			return 0;
		}
		// Peer close: report 0 with no retry flag -> OpenSSL surfaces a clean EOF / SSL_ERROR_ZERO_RETURN.
		if (bClosed)
		{
			return 0;
		}
		return -1;
	}

	*BytesRead = size_t(Read);
	return 1;
}

long FSocketByteTransport::BioCtrl(bio_st* /*Bio*/, int Cmd, long /*Arg1*/, void* /*Arg2*/)
{
	return (Cmd == BIO_CTRL_FLUSH) ? 1 : 0;
}

////////////////////////////////////////////////////////////////////////////////
// Lifecycle.

// The DNS callback runs on a worker; only this mailbox crosses threads. The ticker owns all sockets.
struct FGrpcResolveResult
{
	FCriticalSection Mutex;
	TUniquePtr<FAddressInfoResult> Result; // guarded by Mutex
	TFunction<void()> Wake;                // guarded by Mutex; called (outside the lock) after Result is set
};

TSharedRef<IGrpcByteTransport> FSocketByteTransport::Create(const FString& Host, uint16 Port, const FString& Authority, const FGrpcConnectionPolicy& Policy)
{
	TSharedRef<FSocketByteTransport> Transport = MakeShared<FSocketByteTransport, ESPMode::ThreadSafe>();
	// Connect is started explicitly by the connection; this factory only constructs. We stash the
	// target so a later Connect() with matching args is idempotent. (FNghttp2Transport calls Connect.)
	Transport->Host = Host;
	Transport->Port = Port;
	Transport->Authority = Authority;
	Transport->Policy = Policy;
	return Transport;
}

FSocketByteTransport::FSocketByteTransport() = default;

FSocketByteTransport::~FSocketByteTransport()
{
	TeardownSsl();
	TeardownSocket();
}

void FSocketByteTransport::Connect(const FString& InHost, uint16 InPort, const FString& InAuthority)
{
	// Idempotent if already past Idle (CONTRACT).
	if (State != EGrpcByteConnState::Idle)
	{
		return;
	}

	Host = InHost;
	Port = InPort;
	Authority = InAuthority;

#if UE_BUILD_SHIPPING
	if (Policy.bUsePlaintext)
	{
		Fail(TEXT("plaintext gRPC is disabled in Shipping"));
		return;
	}
#endif

	SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (SocketSubsystem == nullptr)
	{
		Fail(TEXT("No socket subsystem"));
		return;
	}

	if (bUseTestAddresses)
	{
		// Test seam: the addresses (with their own ports) stand in for the DNS result.
		CandidateAddrs = TestAddresses;
		NextCandidate = 0;
		ConnectAttempts = 0;
		State = EGrpcByteConnState::Connecting;
		return;
	}

	PendingResolve = MakeShared<FGrpcResolveResult, ESPMode::ThreadSafe>();
	TSharedRef<FGrpcResolveResult, ESPMode::ThreadSafe> Resolve = PendingResolve.ToSharedRef();
	Resolve->Wake = WakeCallback; // no lock needed: the lookup has not started
	State = EGrpcByteConnState::Connecting;
	SocketSubsystem->GetAddressInfoAsync([Resolve](FAddressInfoResult Result)
	{
		TFunction<void()> Wake;
		{
			FScopeLock Lock(&Resolve->Mutex);
			Resolve->Result = MakeUnique<FAddressInfoResult>(MoveTemp(Result));
			Wake = Resolve->Wake;
		}
		// After publishing: the transport thread may sleep with no socket for this connection.
		if (Wake)
		{
			Wake();
		}
	}, *Host, *FString::FromInt(Port), EAddressInfoFlags::Default, NAME_None, ESocketType::SOCKTYPE_Streaming);
}

void FSocketByteTransport::SetWakeCallback(TFunction<void()> Wake)
{
	WakeCallback = MoveTemp(Wake);
	if (PendingResolve.IsValid())
	{
		FScopeLock Lock(&PendingResolve->Mutex);
		PendingResolve->Wake = WakeCallback;
	}
}

FGrpcSocketInterest FSocketByteTransport::GetSocketInterest() const
{
	FGrpcSocketInterest Interest;
	switch (State)
	{
	case EGrpcByteConnState::Connecting:
		if (PendingResolve.IsValid())
		{
			FScopeLock Lock(&PendingResolve->Mutex);
			Interest.bReadyNow = PendingResolve->Result.IsValid();
		}
		else if (Socket != nullptr)
		{
			Interest.Socket = Socket;
			Interest.bWantWrite = true; // a non-blocking connect completes (or fails) as writable / error
			if (AttemptDeadline >= 0.0)
			{
				// Move on to the next address when this one does not answer in time.
				Interest.WakeAfterSeconds = FMath::Max(0.0, AttemptDeadline - FPlatformTime::Seconds());
			}
		}
		else
		{
			Interest.bReadyNow = true; // addresses known, no attempt started yet
		}
		break;

	case EGrpcByteConnState::Handshaking:
		Interest.Socket = Socket;
		Interest.bWantRead = bHandshakeStarted && !bHandshakeWantsWrite;
		Interest.bWantWrite = bHandshakeStarted && bHandshakeWantsWrite;
		// TickConnecting enters Handshaking without calling SSL_do_handshake: the ClientHello is not sent yet and
		// no socket event will announce that (the peer waits for it).
		Interest.bReadyNow = !bHandshakeStarted;
		break;

	case EGrpcByteConnState::Connected:
		Interest.Socket = Socket;
		Interest.bWantRead = true;
		Interest.bWantWrite = bWriteBlocked || bReadWantsWrite;
		// Plaintext OpenSSL already decrypted but nobody read: no socket event will announce it. SSL_has_pending is
		// not used: it also reports a partial record, for which SSL_read would block (busy loop).
		Interest.bReadyNow = Ssl != nullptr && SSL_pending(Ssl) > 0;
		break;

	default:
		break;
	}
	if (Interest.Socket == nullptr)
	{
		Interest.bWantRead = false;
		Interest.bWantWrite = false;
	}
	return Interest;
}

void FSocketByteTransport::TeardownSsl()
{
	if (Ssl != nullptr)
	{
		// Best-effort close_notify, only for an established session that did not fail fatally. Non-blocking: a
		// single shot is fine for teardown.
		if (SSL_is_init_finished(Ssl) && !bSslFatalError)
		{
			ERR_clear_error();
			SSL_shutdown(Ssl);
		}
		SSL_free(Ssl); // also frees the attached BIO (we transferred ownership via SSL_set0_*bio).
		Ssl = nullptr;
		// The OpenSSL error queue is per thread: do not leak this connection's errors to its next user.
		ERR_clear_error();
	}
	bSslFatalError = false;
	if (SslContext != nullptr)
	{
		SSL_CTX_free(SslContext);
		SslContext = nullptr;
	}
}

void FSocketByteTransport::TeardownSocket()
{
	if (Socket != nullptr && SocketSubsystem != nullptr)
	{
		Socket->Close();
		SocketSubsystem->DestroySocket(Socket);
	}
	Socket = nullptr;
	RemoteAddr.Reset();
	PendingResolve.Reset();
	CandidateAddrs.Reset();
	NextCandidate = 0;
	AttemptDeadline = -1.0;
}

void FSocketByteTransport::Close()
{
	if (State == EGrpcByteConnState::Closed)
	{
		return;
	}
	TeardownSsl();
	TeardownSocket();
	State = EGrpcByteConnState::Closed;
}

void FSocketByteTransport::Fail(const TCHAR* Message, int32 Code, uint32 NativeCode)
{
	// Verbose: the connection logs the failure once (Nghttp2Connection), with this message from Tick/Read/Write.
	UE_LOGF(LogGrpcNghttp2, Verbose, "FSocketByteTransport failed: %ls (code %d)", Message, Code);
	FailMessage = Message;
	FailCode = Code;
	FailNativeCode = NativeCode;
	TeardownSsl();
	TeardownSocket();
	State = EGrpcByteConnState::Failed;
}

////////////////////////////////////////////////////////////////////////////////
// Tick state machine.

FGrpcByteResult FSocketByteTransport::Tick()
{
	switch (State)
	{
	case EGrpcByteConnState::Idle:
		// Connect() not yet called; nothing to do.
		return FGrpcByteResult::Waiting();

	case EGrpcByteConnState::Connecting:
		return TickConnecting();

	case EGrpcByteConnState::Handshaking:
		return TickHandshaking();

	case EGrpcByteConnState::Connected:
		return FGrpcByteResult::Ok();

	case EGrpcByteConnState::Failed:
#if UE_BUILD_SHIPPING
		if (Policy.bUsePlaintext)
		{
			return FGrpcByteResult::MakeError(TEXT("plaintext gRPC is disabled in Shipping"));
		}
#endif
		return FGrpcByteResult::MakeError(FailMessage != nullptr ? FailMessage : TEXT("byte-transport in failed state"), FailCode, FailNativeCode);

	case EGrpcByteConnState::Closed:
	default:
		return FGrpcByteResult::Closed();
	}
}

// The outcome of a non-blocking TCP connect whose socket polled writable.
enum class EGrpcWritableConnect : uint8
{
	Connected,	// established (data waiting, or nothing to read yet)
	Pending,	// not established yet
	Failed,		// refused / unreachable / reset: try the next address
};

// A writable socket is not proof of a connection. Where the socket layer polls with select() (Android and other platforms
// which lack PLATFORM_HAS_BSD_SOCKET_FEATURE_POLL), a failed non-blocking connect is writable and not in
// the except set, so GetConnectionState() does not report the error either, and a refused address would pass for a
// connected one (plaintext: Connected, then the first send fails; TLS: a handshake failure, which does not advance to
// the next address). Peek one byte: a connected socket returns data or would block (FSocket::Recv true), a failed
// connect returns its pending error (ECONNREFUSED, ...), and ENOTCONN means the connect has not completed. A peer that
// accepted and closed at once (recv 0) also counts as failed.
static EGrpcWritableConnect ProbeWritableConnect(FSocket& Socket, ISocketSubsystem& Subsystem)
{
	uint8 Byte = 0;
	int32 BytesRead = 0;
	if (Socket.Recv(&Byte, 1, BytesRead, ESocketReceiveFlags::Peek))
	{
		return EGrpcWritableConnect::Connected;
	}
	return Subsystem.GetLastErrorCode() == SE_ENOTCONN ? EGrpcWritableConnect::Pending : EGrpcWritableConnect::Failed;
}

bool FSocketByteTransport::StartNextAddress()
{
	while (NextCandidate < CandidateAddrs.Num())
	{
		TSharedRef<FInternetAddr> Addr = CandidateAddrs[NextCandidate++];
		FSocket* Candidate = SocketSubsystem->CreateSocket(NAME_Stream, TEXT("GrpcNghttp2"), Addr->GetProtocolType());
		if (Candidate == nullptr)
		{
			continue; // e.g. no IPv6 stack: skip the address
		}
		Candidate->SetNonBlocking(true);
		Candidate->SetNoDelay(true);
		++ConnectAttempts;
		if (!Candidate->Connect(*Addr))
		{
			UE_LOGF(LogGrpcNghttp2, Verbose, "TCP connect to %ls failed at once; trying the next address", *Addr->ToString(true));
			Candidate->Close();
			SocketSubsystem->DestroySocket(Candidate);
			continue;
		}
		Socket = Candidate;
		RemoteAddr = Addr;
		// Every address gets an equal share of the connection's connect budget (FNghttp2Connection fails the whole
		// connect at max(MinConnectTimeoutSeconds, InitialReconnectBackoffSeconds)), so an address that does not
		// answer cannot use up the time the others need. The last address may use whatever is left.
		// Known limits (accepted): the per-address deadline uses the wall clock (FPlatformTime), while the
		// connection-level connect timeout uses the pump clock, so a test that drives a virtual clock only bounds the
		// connection timeout; the time DNS took is not deducted from the budget, so the shares can add up to more than
		// what is left of the connection timeout (the connection timeout still ends the connect); and only the TCP
		// connect advances to the next address: a TLS handshake failure (bad certificate, no h2 ALPN) on an address
		// that accepted TCP fails the connect without trying the remaining addresses.
		const int32 Remaining = CandidateAddrs.Num() - NextCandidate;
		double Timeout = -1.0;
		if (PerAddressTimeoutOverrideSeconds >= 0.0)
		{
			Timeout = PerAddressTimeoutOverrideSeconds;
		}
		else if (Remaining > 0)
		{
			const double Budget = FMath::Max(Policy.MinConnectTimeoutSeconds, Policy.InitialReconnectBackoffSeconds);
			Timeout = Budget / double(CandidateAddrs.Num());
		}
		AttemptDeadline = Timeout >= 0.0 ? FPlatformTime::Seconds() + Timeout : -1.0;
		return true;
	}
	return false;
}

void FSocketByteTransport::CloseAttemptSocket()
{
	if (Socket != nullptr && SocketSubsystem != nullptr)
	{
		Socket->Close();
		SocketSubsystem->DestroySocket(Socket);
	}
	Socket = nullptr;
	RemoteAddr.Reset();
	AttemptDeadline = -1.0;
}

void FSocketByteTransport::SetResolvedAddressesForTest(TArray<TSharedRef<FInternetAddr>> Addresses, double PerAddressTimeoutSeconds)
{
	check(State == EGrpcByteConnState::Idle);
	TestAddresses = MoveTemp(Addresses);
	bUseTestAddresses = true;
	PerAddressTimeoutOverrideSeconds = PerAddressTimeoutSeconds;
}

FGrpcByteResult FSocketByteTransport::TickConnecting()
{
	if (PendingResolve.IsValid())
	{
		TUniquePtr<FAddressInfoResult> Result;
		{
			FScopeLock Lock(&PendingResolve->Mutex);
			Result = MoveTemp(PendingResolve->Result);
		}
		if (!Result.IsValid())
		{
			return FGrpcByteResult::Waiting();
		}
		PendingResolve.Reset();
		if (Result->ReturnCode != SE_NO_ERROR || Result->Results.IsEmpty())
		{
			Fail(TEXT("DNS resolution failed"), int32(Result->ReturnCode));
			return FGrpcByteResult::MakeError(TEXT("DNS resolution failed"), int32(Result->ReturnCode));
		}
		// The resolver returns usable IPv4/IPv6 addresses (in the platform's preferred order) and supplies each
		// address's socket protocol. Each one is tried in turn until one connects.
		CandidateAddrs.Reset();
		for (const FAddressInfoResultData& Entry : Result->Results)
		{
			Entry.Address->SetPort(Port);
			CandidateAddrs.Add(Entry.Address);
		}
		NextCandidate = 0;
		ConnectAttempts = 0;
	}

	if (Socket == nullptr)
	{
		if (!StartNextAddress())
		{
			Fail(TEXT("TCP connect failed for every resolved address"));
			return FGrpcByteResult::MakeError(TEXT("TCP connect failed"));
		}
	}

	check(Socket != nullptr);

	// Poll writability with a zero timeout: a connected non-blocking socket becomes writable.
	const ESocketConnectionState ConnState = Socket->GetConnectionState();
	bool bWritable = ConnState != SCS_ConnectionError && Socket->Wait(ESocketWaitConditions::WaitForWrite, FTimespan::Zero());
	bool bConnectFailed = ConnState == SCS_ConnectionError;
	// Do not trust SCS_Connected: FSocketBSD::GetConnectionState reports it without polling for 5 s after
	// LastActivityTime (initially 0), and on platforms with a process-relative clock that covers the
	// first 5 s of the process while the TCP connect may still be in progress.
	// Do not trust writable alone either: see ProbeWritableConnect.
	if (bWritable)
	{
		const EGrpcWritableConnect Probe = ProbeWritableConnect(*Socket, *SocketSubsystem);
		bWritable = Probe == EGrpcWritableConnect::Connected;
		bConnectFailed = Probe == EGrpcWritableConnect::Failed;
	}
	if (!bWritable)
	{
		const bool bAttemptTimedOut = AttemptDeadline >= 0.0 && FPlatformTime::Seconds() >= AttemptDeadline;
		if (!bConnectFailed && !bAttemptTimedOut)
		{
			return FGrpcByteResult::Waiting();
		}
		// This address refused (or did not answer within its share of the connect budget): try the next one. Only
		// TCP connect failures get here; see StartNextAddress for the limits (TLS failures do not advance).
		UE_LOGF(LogGrpcNghttp2, Verbose, "TCP connect to %ls %ls; trying the next address",
			RemoteAddr.IsValid() ? *RemoteAddr->ToString(true) : TEXT("?"), bAttemptTimedOut ? TEXT("timed out") : TEXT("failed"));
		CloseAttemptSocket();
		if (!StartNextAddress())
		{
			Fail(TEXT("TCP connect failed for every resolved address"));
			return FGrpcByteResult::MakeError(TEXT("TCP connect failed"));
		}
		return FGrpcByteResult::Waiting();
	}
	AttemptDeadline = -1.0;

#if !UE_BUILD_SHIPPING
	// Plaintext is opt-in; nghttp2 sends its HTTP/2 client preface when Tick reports Connected.
	if (Policy.bUsePlaintext)
	{
		NegotiatedAlpn = TEXT("h2");
		State = EGrpcByteConnState::Connected;
		return FGrpcByteResult::Ok();
	}
#endif

	// TCP up. Build the SSL object + custom BIO and move to handshaking.
	SslContext = CreateContext();
	SSL_CTX* Context = SslContext;
	if (Context == nullptr)
	{
		Fail(TEXT("SSL context unavailable"));
		return FGrpcByteResult::MakeError(TEXT("SSL context unavailable"));
	}

	Ssl = SSL_new(Context);
	if (Ssl == nullptr)
	{
		Fail(TEXT("SSL_new failed"), int32(ERR_get_error()));
		return FGrpcByteResult::MakeError(TEXT("SSL_new failed"));
	}
	SSL_set_connect_state(Ssl);
	SSL_set_app_data(Ssl, this); // read by VerifyCertificateCallback
	// A would-block SSL_write must be retried with the same data, but FNghttp2Connection re-submits the
	// pending bytes from its own buffer (a different address). Without this mode OpenSSL fails the retry
	// with SSL_R_BAD_WRITE_RETRY whenever the socket send buffer fills (large messages).
	SSL_set_mode(Ssl, SSL_MODE_ACCEPT_MOVING_WRITE_BUFFER);

	BIO* Bio = BIO_new(GetOrCreateBioMethod());
	if (Bio == nullptr)
	{
		Fail(TEXT("BIO_new failed"));
		return FGrpcByteResult::MakeError(TEXT("BIO_new failed"));
	}
	BIO_set_data(Bio, this);
	BIO_set_init(Bio, 1);
	SSL_set0_rbio(Ssl, Bio);
	SSL_set0_wbio(Ssl, Bio);
	BIO_up_ref(Bio); // one ref for rbio, one for wbio.

	const FTCHARToUTF8 HostUtf8(*Host);
	// SNI is defined for DNS names; for an IP literal verify the certificate's IP SAN instead.
	// Detect an IPv4/IPv6 literal with OpenSSL's pure parser. ISocketSubsystem::GetAddressFromString is
	// not safe here: on a miss (any DNS name) it reads the platform socket error, which on Windows can be
	// a stale unrelated code (e.g. CRYPT_E_NOT_FOUND from root-certificate loading) and trips
	// check(0) in TranslateErrorCode.
	ASN1_OCTET_STRING* IpLiteral = a2i_IPADDRESS(HostUtf8.Get());
	const bool bIpLiteral = IpLiteral != nullptr;
	ASN1_OCTET_STRING_free(IpLiteral);
	if ((!bIpLiteral && SSL_set_tlsext_host_name(Ssl, HostUtf8.Get()) != 1) ||
		(bIpLiteral ? X509_VERIFY_PARAM_set1_ip_asc(SSL_get0_param(Ssl), HostUtf8.Get()) != 1 :
			SSL_set1_host(Ssl, HostUtf8.Get()) != 1) ||
		SSL_set_alpn_protos(Ssl, GAlpnH2, sizeof(GAlpnH2)) != 0)
	{
		Fail(TEXT("TLS SNI, hostname verification or ALPN configuration failed"));
		return FGrpcByteResult::MakeError(TEXT("TLS configuration failed"));
	}

	State = EGrpcByteConnState::Handshaking;
	return FGrpcByteResult::Waiting();
}

FGrpcByteResult FSocketByteTransport::TickHandshaking()
{
	check(Ssl != nullptr);

	bHandshakeStarted = true;
	// SSL_get_error reports SSL_ERROR_SSL for any error already queued on this thread: start from an empty queue.
	ERR_clear_error();
	const int32 Result = SSL_do_handshake(Ssl);
	if (Result != 1)
	{
		const int32 Err = SSL_get_error(Ssl, Result);
		if (Err == SSL_ERROR_WANT_READ || Err == SSL_ERROR_WANT_WRITE)
		{
			bHandshakeWantsWrite = Err == SSL_ERROR_WANT_WRITE;
			return FGrpcByteResult::Waiting();
		}
		UE_LOGF(LogGrpcNghttp2, Log, "TLS handshake failed: SSL_get_error %d, socket status '%ls', OpenSSL last code 0x%lx",
			Err, SocketSubsystem != nullptr ? SocketSubsystem->GetSocketError(LastSocketError) : TEXT("n/a"),
			static_cast<unsigned long>(ERR_peek_last_error()));
		bSslFatalError = Err == SSL_ERROR_SSL || Err == SSL_ERROR_SYSCALL;
		// The connection logs the one Warning for the failure: hand it the reason (static text, ssl error, OpenSSL error).
		const TCHAR* Message = bCertificateRejected ? TEXT("TLS certificate rejected by the engine certificate manager") : TEXT("TLS handshake failed");
		const uint32 NativeCode = static_cast<uint32>(ERR_peek_last_error());
		Fail(Message, Err, NativeCode);
		return FGrpcByteResult::MakeError(Message, Err, NativeCode);
	}

	// Verify the peer certificate chain + hostname.
	const long VerifyResult = SSL_get_verify_result(Ssl);
	if (VerifyResult != X509_V_OK)
	{
		const TCHAR* Msg;
		switch (VerifyResult)
		{
		case X509_V_ERR_CERT_HAS_EXPIRED:				Msg = TEXT("certificate has expired (check local date)"); break;
		case X509_V_ERR_CERT_NOT_YET_VALID:				Msg = TEXT("certificate not yet valid (check local date)"); break;
		case X509_V_ERR_DEPTH_ZERO_SELF_SIGNED_CERT:	Msg = TEXT("self-signed certificate"); break;
		case X509_V_ERR_SELF_SIGNED_CERT_IN_CHAIN:		Msg = TEXT("self-signed certificate in chain"); break;
		case X509_V_ERR_HOSTNAME_MISMATCH:				Msg = TEXT("certificate hostname mismatch"); break;
		default:										Msg = TEXT("x509 verification error"); break;
		}
		Fail(Msg, int32(VerifyResult));
		return FGrpcByteResult::MakeError(Msg, int32(VerifyResult));
	}

	if (!Policy.PinnedSpkiSha256.IsEmpty())
	{
#if OPENSSL_VERSION_NUMBER >= 0x30000000L
		X509* Certificate = SSL_get1_peer_certificate(Ssl); // 3.x name; both take a reference, freed below
#else
		X509* Certificate = SSL_get_peer_certificate(Ssl);
#endif
		uint8 Digest[EVP_MAX_MD_SIZE];
		unsigned int DigestSize = 0;
		// The pin is SHA-256 over the DER-encoded SubjectPublicKeyInfo (RFC 7469). X509_pubkey_digest()
		// would hash only the public-key BIT STRING contents, which does not match that convention.
		bool bDigestOk = false;
		if (Certificate != nullptr)
		{
			unsigned char* SpkiDer = nullptr;
			const int SpkiLen = i2d_X509_PUBKEY(X509_get_X509_PUBKEY(Certificate), &SpkiDer);
			if (SpkiLen > 0 && SpkiDer != nullptr)
			{
				bDigestOk = EVP_Digest(SpkiDer, size_t(SpkiLen), Digest, &DigestSize, EVP_sha256(), nullptr) == 1 && DigestSize == 32;
			}
			OPENSSL_free(SpkiDer);
		}
		if (Certificate != nullptr)
		{
			X509_free(Certificate);
		}
		// Base64 is case-sensitive; TArray<FString>::Contains would compare case-insensitively.
		const FString Encoded = bDigestOk ? FBase64::Encode(Digest, DigestSize) : FString();
		if (!bDigestOk || !Algo::AnyOf(Policy.PinnedSpkiSha256,
			[&Encoded](const FString& Pin) { return Pin.Equals(Encoded, ESearchCase::CaseSensitive); }))
		{
			Fail(TEXT("TLS certificate SPKI pin mismatch"));
			return FGrpcByteResult::MakeError(TEXT("TLS certificate SPKI pin mismatch"));
		}
	}

	// Verify ALPN negotiated "h2".
	const uint8* AlpnProto = nullptr;
	uint32 AlpnLen = 0;
	SSL_get0_alpn_selected(Ssl, &AlpnProto, &AlpnLen);
	if (AlpnProto == nullptr || AlpnLen != 2 || AlpnProto[0] != 'h' || AlpnProto[1] != '2')
	{
		Fail(TEXT("ALPN did not negotiate h2"));
		return FGrpcByteResult::MakeError(TEXT("ALPN did not negotiate h2"));
	}

	NegotiatedAlpn = FString::ConstructFromPtrSize(reinterpret_cast<const ANSICHAR*>(AlpnProto), int32(AlpnLen));
	State = EGrpcByteConnState::Connected;
	return FGrpcByteResult::Ok();
}

////////////////////////////////////////////////////////////////////////////////
// Post-handshake plaintext I/O (SSL_write/SSL_read with WANT_* -> Waiting mapping, Peer.inl).

FGrpcByteResult FSocketByteTransport::Write(TArrayView<const uint8> Bytes)
{
	if (State == EGrpcByteConnState::Closed)
	{
		return FGrpcByteResult::Closed();
	}
	if (State != EGrpcByteConnState::Connected || (Ssl == nullptr
#if !UE_BUILD_SHIPPING
		&& !Policy.bUsePlaintext
#endif
	))
	{
		return FGrpcByteResult::MakeError(TEXT("Write before Connected"));
	}
	if (Bytes.Num() == 0)
	{
		return FGrpcByteResult::Ok(0);
	}
#if !UE_BUILD_SHIPPING
	if (Policy.bUsePlaintext)
	{
		int32 Sent = 0;
		bool bWouldBlock = false;
		if (SocketSend(Bytes.GetData(), Bytes.Num(), Sent, bWouldBlock))
		{
			bWriteBlocked = false;
			return FGrpcByteResult::Ok(Sent);
		}
		if (bWouldBlock)
		{
			bWriteBlocked = true;
			return FGrpcByteResult::Waiting();
		}
		Fail(TEXT("plaintext socket write failed"));
		return FGrpcByteResult::MakeError(TEXT("plaintext socket write failed"));
	}
#endif

	ERR_clear_error(); // see TickHandshaking
	const int32 Result = SSL_write(Ssl, Bytes.GetData(), Bytes.Num());
	if (Result > 0)
	{
		bWriteBlocked = false;
		return FGrpcByteResult::Ok(Result);
	}

	const int32 Err = SSL_get_error(Ssl, Result);
	if (Err == SSL_ERROR_WANT_READ || Err == SSL_ERROR_WANT_WRITE)
	{
		// WANT_READ (TLS 1.3 key update / post-handshake messages; renegotiation is disabled) is covered by the read interest a connected transport always has.
		bWriteBlocked = Err == SSL_ERROR_WANT_WRITE;
		return FGrpcByteResult::Waiting();
	}
	if (Err == SSL_ERROR_ZERO_RETURN)
	{
		Close();
		return FGrpcByteResult::Closed();
	}
	bSslFatalError = Err == SSL_ERROR_SSL || Err == SSL_ERROR_SYSCALL;
	Fail(TEXT("SSL_write error"), Err);
	return FGrpcByteResult::MakeError(TEXT("SSL_write error"), Err);
}

FGrpcByteResult FSocketByteTransport::Read(TArrayView<uint8> Out)
{
	if (State == EGrpcByteConnState::Closed)
	{
		return FGrpcByteResult::Closed();
	}
	if (State != EGrpcByteConnState::Connected || (Ssl == nullptr
#if !UE_BUILD_SHIPPING
		&& !Policy.bUsePlaintext
#endif
	))
	{
		return FGrpcByteResult::MakeError(TEXT("Read before Connected"));
	}
	if (Out.Num() == 0)
	{
		return FGrpcByteResult::Waiting();
	}
#if !UE_BUILD_SHIPPING
	if (Policy.bUsePlaintext)
	{
		int32 ReadCount = 0;
		bool bWouldBlock = false;
		bool bClosed = false;
		if (SocketRecv(Out.GetData(), Out.Num(), ReadCount, bWouldBlock, bClosed))
		{
			return FGrpcByteResult::Ok(ReadCount);
		}
		if (bWouldBlock)
		{
			return FGrpcByteResult::Waiting();
		}
		if (bClosed)
		{
			Close();
			return FGrpcByteResult::Closed();
		}
		Fail(TEXT("plaintext socket read failed"));
		return FGrpcByteResult::MakeError(TEXT("plaintext socket read failed"));
	}
#endif

	ERR_clear_error(); // see TickHandshaking
	const int32 Result = SSL_read(Ssl, Out.GetData(), Out.Num());
	if (Result > 0)
	{
		bReadWantsWrite = false;
		// Contract: never return Ok with NumBytes == 0 (Result > 0 guarantees this).
		return FGrpcByteResult::Ok(Result);
	}

	const int32 Err = SSL_get_error(Ssl, Result);
	if (Err == SSL_ERROR_WANT_READ || Err == SSL_ERROR_WANT_WRITE)
	{
		bReadWantsWrite = Err == SSL_ERROR_WANT_WRITE;
		return FGrpcByteResult::Waiting();
	}
	if (Err == SSL_ERROR_ZERO_RETURN)
	{
		// Clean TLS close_notify from peer.
		Close();
		return FGrpcByteResult::Closed();
	}
	bSslFatalError = Err == SSL_ERROR_SSL || Err == SSL_ERROR_SYSCALL;
	Fail(TEXT("SSL_read error"), Err);
	return FGrpcByteResult::MakeError(TEXT("SSL_read error"), Err);
}

////////////////////////////////////////////////////////////////////////////////
// Raw non-blocking socket helpers used by the BIO callbacks.

bool FSocketByteTransport::SocketSend(const uint8* Data, int32 Size, int32& OutSent, bool& bOutWouldBlock)
{
	OutSent = 0;
	bOutWouldBlock = false;
	if (Socket == nullptr)
	{
		return false;
	}

	int32 BytesSent = 0;
	if (Socket->Send(Data, Size, BytesSent))
	{
		if (BytesSent > 0)
		{
			OutSent = BytesSent;
			return true;
		}
		// 0 bytes on a non-blocking send means would-block on most subsystems.
		bOutWouldBlock = true;
		return false;
	}

	// Distinguish would-block from a hard error via the subsystem's last error.
	if (SocketSubsystem != nullptr)
	{
		const ESocketErrors LastErr = SocketSubsystem->GetLastErrorCode();
		// ENOTCONN during the handshake means the TCP connect is still completing (same as other engine socket users).
		if (LastErr == SE_EWOULDBLOCK || LastErr == SE_TRY_AGAIN || LastErr == SE_NO_ERROR
			|| (LastErr == SE_ENOTCONN && State == EGrpcByteConnState::Handshaking))
		{
			bOutWouldBlock = true;
			return false;
		}
		LastSocketError = LastErr;
	}
	return false;
}

bool FSocketByteTransport::SocketRecv(uint8* Out, int32 Size, int32& OutRead, bool& bOutWouldBlock, bool& bOutClosed)
{
	OutRead = 0;
	bOutWouldBlock = false;
	bOutClosed = false;
	if (Socket == nullptr)
	{
		return false;
	}

	// FSocketBSD::Recv contract on stream sockets: true + BytesRead>0 is data; true + 0 bytes is
	// EWOULDBLOCK (nothing to read yet, NOT an error); false is a graceful peer close (recv()==0) or a
	// hard error such as ECONNRESET. The thread's last-error code is stale for a graceful close, so it
	// cannot be used to tell would-block apart from close.
	int32 BytesRead = 0;
	if (Socket->Recv(Out, Size, BytesRead, ESocketReceiveFlags::None))
	{
		if (BytesRead > 0)
		{
			OutRead = BytesRead;
			return true;
		}
		bOutWouldBlock = true;
		return false;
	}

	if (SocketSubsystem != nullptr)
	{
		LastSocketError = SocketSubsystem->GetLastErrorCode();
	}
	bOutClosed = true;
	return false;
}

} // namespace UE::Grpc::Nghttp2
