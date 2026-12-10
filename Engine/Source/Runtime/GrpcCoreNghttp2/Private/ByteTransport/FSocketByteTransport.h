// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ByteTransport/IGrpcByteTransport.h"
#include "GrpcCore/IGrpcTransport.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "SocketTypes.h"
#include "Templates/SharedPointer.h"

class FInternetAddr;
class FSocket;
class ISocketSubsystem;

// Forward-declare the OpenSSL handle types at GLOBAL scope so this header pulls in NO OpenSSL/Windows
// headers AND so the elaborated specifiers below bind to the real ::bio_st / ::ssl_ctx_st defined by
// <openssl/...> in the .cpp (declaring them inside the namespace would create phantom
// UE::Grpc::Nghttp2::bio_st types that the OpenSSL BIO*/SSL_CTX* arguments would fail to match). The
// .cpp owns all of <openssl/...> behind THIRD_PARTY_INCLUDES_START/END.
struct ssl_st;
typedef struct ssl_st SSL;
struct bio_st;
struct ssl_ctx_st;
struct x509_store_ctx_st;

namespace UE::Grpc::Nghttp2
{

struct FGrpcResolveResult;

// FSocketByteTransport — the REAL IGrpcByteTransport over ISocketSubsystem FSocket + an OpenSSL SSL*
// with a custom BIO that bridges Write/Read to the non-blocking socket. Mirrors the IoStore
// HttpClient Peer.inl/Socket.inl idioms (Ssl_BioWrite/Ssl_BioRead, non-blocking SSL_do_handshake
// loop, ALPN advertise "h2" + verify).
//
// THREADING: all transport methods are driven on the owning connection's pump host thread (the
// transport thread by default). Only the async DNS callback runs on a worker; it transfers the
// result through a locked mailbox without touching the transport, socket or SSL state.
class FSocketByteTransport final : public IGrpcByteTransport
{
public:
	// Factory used by FNghttp2Transport's default ByteTransportFactory. Matches the
	// TFunction<TSharedRef<IGrpcByteTransport>(Host, Port, Authority)> signature.
	static TSharedRef<IGrpcByteTransport> Create(const FString& Host, uint16 Port, const FString& Authority, const FGrpcConnectionPolicy& Policy = FGrpcConnectionPolicy());

	FSocketByteTransport();
	virtual ~FSocketByteTransport() override;

	// IGrpcByteTransport
	virtual void Connect(const FString& Host, uint16 Port, const FString& Authority) override;
	virtual FGrpcByteResult Tick() override;
	virtual FGrpcByteResult Write(TArrayView<const uint8> Bytes) override;
	virtual FGrpcByteResult Read(TArrayView<uint8> Out) override;
	virtual void Close() override;
	virtual EGrpcByteConnState GetState() const override { return State; }
	virtual FString GetNegotiatedAlpn() const override { return NegotiatedAlpn; }
	// Connecting: no socket while DNS resolves (bReadyNow once the result is in), then the socket for write
	// (connect completion). Handshaking: bReadyNow until the first SSL_do_handshake (ClientHello not sent yet), then
	// read or write as OpenSSL last asked. Connected: read always, write only
	// while a write (or a read that needs a write) would block; bReadyNow while OpenSSL holds decrypted plaintext
	// (SSL_pending), which no socket event would announce.
	virtual FGrpcSocketInterest GetSocketInterest() const override;
	// Stored for the async DNS completion, which runs on a worker (or inline) and calls it after publishing the
	// result.
	virtual void SetWakeCallback(TFunction<void()> Wake) override;

	// The custom BIO bridges OpenSSL's plaintext I/O to the non-blocking FSocket (Peer.inl pattern).
	// These are the BIO_meth_set_write_ex / read_ex / ctrl callbacks. They are public because the
	// file-static GetOrCreateBioMethod() in the .cpp takes their addresses (not inside a WITH_SSL guard; the .cpp always builds it).
	// Do not call them directly; OpenSSL invokes them on a BIO whose data pointer is this transport.
	static int BioWrite(::bio_st* Bio, const char* Data, size_t Size, size_t* BytesWritten);
	static int BioRead(::bio_st* Bio, char* Data, size_t Size, size_t* BytesRead);
	static long BioCtrl(::bio_st* Bio, int Cmd, long Arg1, void* Arg2);

	// The SSL_CTX verify callback (SSL_CTX_set_verify): after OpenSSL accepted the chain (and the host name), the
	// leaf is also checked by the engine certificate manager (ISslCertificateManager::VerifySslCertificates with the
	// target host: engine pinned keys and FSslCertificateDelegates::VerifySslCertificates) when WITH_SSL. Finds the
	// transport through SSL_get_app_data on the SSL of the store context; refuses a handshake that has none.
	// Public so tests can run it against a store context they build (no TLS listener needed).
	static int VerifyCertificateCallback(int PreverifyOk, ::x509_store_ctx_st* StoreContext);

	// --- test seams ---
	// Builds the TLS context a handshake would use (min TLS 1.2, no compression, AEAD TLS 1.2 suites, verify
	// callback, trusted roots). The caller frees it with SSL_CTX_free. Null on failure.
	::ssl_ctx_st* CreateContextForTest() const { return CreateContext(); }
	// Replaces DNS: Connect tries these addresses (ports as given) in order. PerAddressTimeoutSeconds >= 0 bounds
	// every attempt (also the last). Before Connect only.
	void SetResolvedAddressesForTest(TArray<TSharedRef<FInternetAddr>> Addresses, double PerAddressTimeoutSeconds);
	// TCP connect attempts started for the current target (addresses whose socket could be created).
	int32 GetConnectAttemptsForTest() const { return ConnectAttempts; }
	// Times VerifyCertificateCallback ran its engine check (a leaf OpenSSL accepted) for this transport.
	int32 GetVerifyCallbackCountForTest() const { return VerifyCallbackCount; }

private:
	// Raw non-blocking socket Send/Recv used by the BIO callbacks. Map FSocket results to a
	// minimal {bytes, would-block, error} tri-state via the out-params.
	bool SocketSend(const uint8* Data, int32 Size, int32& OutSent, bool& bOutWouldBlock);
	bool SocketRecv(uint8* Out, int32 Size, int32& OutRead, bool& bOutWouldBlock, bool& bOutClosed);

	// One-step drivers for the connect/handshake state machine (called from Tick()).
	FGrpcByteResult TickConnecting();
	FGrpcByteResult TickHandshaking();

	// Starts a non-blocking connect to the next candidate address (skipping ones whose socket cannot be created or
	// whose connect fails at once). False when none is left.
	bool StartNextAddress();
	// Destroys the socket of a failed attempt (before the next address is tried).
	void CloseAttemptSocket();

	// Build a per-connection context so policy CA roots cannot leak across channels.
	::ssl_ctx_st* CreateContext() const;

	void Fail(const TCHAR* Message, int32 Code = 0, uint32 NativeCode = 0);
	void TeardownSsl();
	void TeardownSocket();

	// Target.
	FString Host;
	FString Authority;
	uint16 Port = 0;
	FGrpcConnectionPolicy Policy;
	TSharedPtr<FGrpcResolveResult, ESPMode::ThreadSafe> PendingResolve;
	TFunction<void()> WakeCallback;

	// Connection state machine.
	EGrpcByteConnState State = EGrpcByteConnState::Idle;
	FString NegotiatedAlpn;
	// The last Fail() reason (static string literal) and code, reported by Tick() in the Failed state.
	const TCHAR* FailMessage = nullptr;
	int32 FailCode = 0;
	uint32 FailNativeCode = 0;

	// Socket. ISocketSubsystem owns destruction (DestroySocket); held raw + cleaned up in TeardownSocket.
	ISocketSubsystem* SocketSubsystem = nullptr;
	FSocket* Socket = nullptr;
	ESocketErrors LastSocketError = SE_NO_ERROR; // last hard socket error, for handshake diagnostics
	TSharedPtr<FInternetAddr> RemoteAddr;

	// Resolved addresses still to try (in resolver order) and the attempt in flight.
	TArray<TSharedRef<FInternetAddr>> CandidateAddrs;
	int32 NextCandidate = 0;
	int32 ConnectAttempts = 0;
	double AttemptDeadline = -1.0; // FPlatformTime::Seconds() when the current attempt moves on; negative: none
	// Test seam (SetResolvedAddressesForTest).
	TArray<TSharedRef<FInternetAddr>> TestAddresses;
	bool bUseTestAddresses = false;
	double PerAddressTimeoutOverrideSeconds = -1.0;
	mutable int32 VerifyCallbackCount = 0; // owning thread (the handshake runs there)
	mutable bool bCertificateRejected = false; // set by the verify callback; owning thread

	// TLS. SSL* owned here (SSL_free in TeardownSsl); the BIO is owned by the SSL after SSL_set0_*bio.
	SSL* Ssl = nullptr;
	::ssl_ctx_st* SslContext = nullptr;
	bool bSslFatalError = false; // SSL_ERROR_SSL / SSL_ERROR_SYSCALL seen: TeardownSsl skips SSL_shutdown

	// Readiness bookkeeping for GetSocketInterest.
	bool bHandshakeStarted = false;    // SSL_do_handshake was called at least once (the ClientHello went out)
	bool bHandshakeWantsWrite = false; // last SSL_do_handshake asked for WANT_WRITE
	bool bWriteBlocked = false;        // last Write returned Waiting
	bool bReadWantsWrite = false;      // last SSL_read asked for WANT_WRITE
};

} // namespace UE::Grpc::Nghttp2
