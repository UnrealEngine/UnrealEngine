// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VVMSocket.h"

#include "Async/Mutex.h"
#include "Misc/Timespan.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

struct bio_st;
struct ssl_ctx_st;
struct ssl_st;

namespace Verse::SocketDebugger
{
struct FBioDeleter
{
	void operator()(bio_st* Bio) const;
};

struct FSslDeleter
{
	void operator()(ssl_st* Ssl) const;
};

struct FSslContextDeleter
{
	void operator()(ssl_ctx_st* SslContext) const;
};

using FUniqueBio = TUniquePtr<bio_st, FBioDeleter>;

using FUniqueSsl = TUniquePtr<ssl_st, FSslDeleter>;

using FUniqueSslContext = TUniquePtr<ssl_ctx_st, FSslContextDeleter>;

// How long a debug adapter has to complete the TLS handshake after connecting.  Connections are accepted one at a time,
// so this bounds how long a stalled one holds up the next.  It is well under the debug adapter's own budget for
// connecting and handshaking (`DEFAULT_CONNECT_TIMEOUT_MS` in `socketUtil.ts`), so that one waiting behind a stalled
// connection still completes.
inline constexpr double TlsHandshakeTimeoutSeconds = 2.0;

// Server-side TLS 1.2 configuration in which both ends authenticate with a pre-shared key.  Shared by the
// connections accepted for one listen.
class FTlsContext
{
public:
	// Generates a key.  Returns null if TLS is unavailable.
	static TSharedPtr<FTlsContext> Create();

	// Uses `PreSharedKey`.  Returns null if it is empty or TLS is unavailable.
	static TSharedPtr<FTlsContext> Create(TConstArrayView<uint8> PreSharedKey);

	~FTlsContext();

	// `SslContext` points back at this, for the pre-shared key.
	FTlsContext(const FTlsContext&) = delete;
	FTlsContext& operator=(const FTlsContext&) = delete;
	FTlsContext(FTlsContext&&) = delete;
	FTlsContext& operator=(FTlsContext&&) = delete;

	const TArray<uint8>& GetPreSharedKey() const
	{
		return PreSharedKey;
	}

private:
	FTlsContext(FUniqueSslContext SslContext, TArray<uint8> PreSharedKey);

	FUniqueSslContext SslContext;

	TArray<uint8> PreSharedKey;

	friend class FTlsSocket;
};

// TLS over a client socket.  OpenSSL never touches the socket.  It reads and writes ciphertext through memory BIOs,
// and this class moves ciphertext between them and the socket.  That keeps the socket I/O, which can block, out
// from under the locks guarding the `SSL` object, which OpenSSL doesn't allow to be used from several threads at
// once.  See `SslMutex` and `SendMutex`.
class FTlsSocket final : public ISocket
{
public:
	// Performs the server side of the handshake on `Socket`.  Returns null on failure, including when the handshake
	// takes longer than `Timeout`.
	static TUniquePtr<FTlsSocket> Accept(const TSharedRef<FTlsContext>& Context, FUniqueSocket Socket, FTimespan Timeout);

	~FTlsSocket() override;

	bool Recv(uint8* Data, int32 Num, int32& BytesRead) override;

	bool Send(const uint8* Data, int32 Num, int32& BytesSent) override;

	void Shutdown() override;

private:
	FTlsSocket(TSharedRef<FTlsContext> Context, FUniqueSocket Socket, FUniqueSsl Ssl);

#if WITH_SSL
	bool Handshake(FTimespan Timeout);

	enum class EFillResult
	{
		Filled,
		EndOfStream,
		Error
	};

	EFillResult Fill();

	bool NeedsFlush() const;

	bool Flush();
#endif

	// Keeps `Ssl`'s `SSL_CTX` alive.
	TSharedRef<FTlsContext> Context;

	FUniqueSocket Socket;

	// Guards `Ssl`, including its BIOs.  Every OpenSSL call on them is made while holding it.  It is never held
	// across socket I/O, so that a `Recv` blocked on the socket doesn't block `Send`s.
	UE::FMutex SslMutex;

	// Held while draining ciphertext from `OutBio` and sending it, so that ciphertext reaches the socket in the
	// order `Ssl` produced it, and by `Send` for its whole duration, so that writes from different threads don't
	// interleave.  Always acquired before `SslMutex`.
	UE::FMutex SendMutex;

	FUniqueSsl Ssl;
};
} // namespace Verse::SocketDebugger
