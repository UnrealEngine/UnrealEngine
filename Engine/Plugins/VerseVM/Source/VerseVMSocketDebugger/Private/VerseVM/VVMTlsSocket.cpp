// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VVMTlsSocket.h"
#include "VVMSocketDebuggerLog.h"

#include "Async/UniqueLock.h"
#include "HAL/PlatformTime.h"

#if WITH_SSL
#include "Interfaces/ISslManager.h"
#include "SslModule.h"

#define UI UI_ST
THIRD_PARTY_INCLUDES_START
#include <openssl/err.h>
#include <openssl/rand.h>
#include <openssl/ssl.h>
THIRD_PARTY_INCLUDES_END
#undef UI
#endif

namespace Verse::SocketDebugger
{
#if WITH_SSL
namespace
{
constexpr int32 PreSharedKeySize = 32;

// TLS 1.2's ECDHE-PSK suites give forward secrecy without certificates.  The debug adapter must use the same one.
constexpr const char* CipherList = "ECDHE-PSK-CHACHA20-POLY1305";

// Drains this thread's OpenSSL error queue into a string for logging.
FString GetOpenSslErrors()
{
	FString Result;
	while (unsigned long Error = ERR_get_error())
	{
		char Buffer[256];
		ERR_error_string_n(Error, Buffer, sizeof(Buffer));
		if (!Result.IsEmpty())
		{
			Result += TEXT("; ");
		}
		Result += UTF8_TO_TCHAR(Buffer);
	}
	return Result;
}

bool InitializeSsl()
{
	// Held for the life of the process rather than released with each context.  `FSslManager`'s count isn't
	// thread-safe, and contexts can be destroyed off the game thread.
	static bool bInitialized = [] {
		if (FSslModule::Get().GetSslManager().InitializeSsl())
		{
			return true;
		}
		// `FSslManager` only initializes OpenSSL in monolithic builds.  Otherwise each module links its own copy, so
		// initialize this module's, as `DTLSHandlerComponent` does.
		auto Opts = OPENSSL_INIT_LOAD_SSL_STRINGS | OPENSSL_INIT_LOAD_CRYPTO_STRINGS | OPENSSL_INIT_ADD_ALL_CIPHERS | OPENSSL_INIT_ADD_ALL_DIGESTS;
		if (OPENSSL_init_ssl(Opts, nullptr) != 1)
		{
			return false;
		}
		return true;
	}();
	return bInitialized;
}

unsigned int OnPreSharedKey(SSL* Ssl, const char* Identity, unsigned char* Psk, unsigned int MaxPskLen)
{
	// The identity is ignored.  Knowing the key is what authenticates the debug adapter.
	const FTlsContext* Context = static_cast<const FTlsContext*>(SSL_CTX_get_app_data(SSL_get_SSL_CTX(Ssl)));
	const TArray<uint8>& Key = Context->GetPreSharedKey();
	if (static_cast<unsigned int>(Key.Num()) > MaxPskLen)
	{
		return 0;
	}
	FMemory::Memcpy(Psk, Key.GetData(), Key.Num());
	return static_cast<unsigned int>(Key.Num());
}
} // namespace

void FBioDeleter::operator()(BIO* Bio) const
{
	BIO_free(Bio);
}

void FSslDeleter::operator()(SSL* Ssl) const
{
	SSL_free(Ssl);
}

void FSslContextDeleter::operator()(SSL_CTX* SslContext) const
{
	SSL_CTX_free(SslContext);
}

TSharedPtr<FTlsContext> FTlsContext::Create()
{
	if (!InitializeSsl())
	{
		UE_LOGF(LogVerseVMSocketDebugger, Warning, "Failed to initialize SSL for the Verse VM debugger.");
		return nullptr;
	}
	uint8 Key[PreSharedKeySize];
	ERR_clear_error();
	if (RAND_bytes(Key, PreSharedKeySize) != 1)
	{
		UE_LOGF(LogVerseVMSocketDebugger, Warning, "Failed to generate the Verse VM debugger pre-shared key: %ls", *GetOpenSslErrors());
		return nullptr;
	}
	TSharedPtr<FTlsContext> Result = Create(Key);
	OPENSSL_cleanse(Key, sizeof(Key));
	return Result;
}

TSharedPtr<FTlsContext> FTlsContext::Create(TConstArrayView<uint8> PreSharedKey)
{
	if (PreSharedKey.IsEmpty())
	{
		UE_LOGF(LogVerseVMSocketDebugger, Warning, "The Verse VM debugger pre-shared key is empty.");
		return nullptr;
	}
	if (!InitializeSsl())
	{
		UE_LOGF(LogVerseVMSocketDebugger, Warning, "Failed to initialize SSL for the Verse VM debugger.");
		return nullptr;
	}
	FUniqueSslContext SslContext{SSL_CTX_new(TLS_server_method())};
	if (!SslContext)
	{
		UE_LOGF(LogVerseVMSocketDebugger, Warning, "Failed to create the Verse VM debugger SSL context: %ls", *GetOpenSslErrors());
		return nullptr;
	}
	if (SSL_CTX_set_min_proto_version(SslContext.Get(), TLS1_2_VERSION) != 1
		|| SSL_CTX_set_max_proto_version(SslContext.Get(), TLS1_2_VERSION) != 1
		|| SSL_CTX_set_cipher_list(SslContext.Get(), CipherList) != 1)
	{
		UE_LOGF(LogVerseVMSocketDebugger, Warning, "Failed to configure the Verse VM debugger SSL context: %ls", *GetOpenSslErrors());
		return nullptr;
	}
	// Without renegotiation, `SSL_read` and `SSL_write` never need to wait on each other after the handshake.
	SSL_CTX_set_options(SslContext.Get(), SSL_OP_NO_RENEGOTIATION | SSL_OP_NO_COMPRESSION | SSL_OP_NO_TICKET);
	return MakeShareable(new FTlsContext(::MoveTemp(SslContext), TArray<uint8>(PreSharedKey)));
}

FTlsContext::FTlsContext(FUniqueSslContext SslContext, TArray<uint8> PreSharedKey)
	: SslContext{::MoveTemp(SslContext)}
	, PreSharedKey{::MoveTemp(PreSharedKey)}
{
	// For `OnPreSharedKey`.
	SSL_CTX_set_app_data(this->SslContext.Get(), this);
	SSL_CTX_set_psk_server_callback(this->SslContext.Get(), &OnPreSharedKey);
}

FTlsContext::~FTlsContext()
{
	OPENSSL_cleanse(PreSharedKey.GetData(), PreSharedKey.Num());
}

TUniquePtr<FTlsSocket> FTlsSocket::Accept(const TSharedRef<FTlsContext>& Context, FUniqueSocket Socket, FTimespan Timeout)
{
	FUniqueSsl Ssl{SSL_new(Context->SslContext.Get())};
	if (!Ssl)
	{
		return nullptr;
	}
	FUniqueBio InBio{BIO_new(BIO_s_mem())};
	if (!InBio)
	{
		return nullptr;
	}
	SSL_set0_rbio(Ssl.Get(), InBio.Release());
	FUniqueBio OutBio{BIO_new(BIO_s_mem())};
	if (!OutBio)
	{
		return nullptr;
	}
	SSL_set0_wbio(Ssl.Get(), OutBio.Release());
	SSL_set_accept_state(Ssl.Get());
	TUniquePtr<FTlsSocket> Result{new FTlsSocket(Context, ::MoveTemp(Socket), ::MoveTemp(Ssl))};
	if (!Result->Handshake(Timeout))
	{
		return nullptr;
	}
	return Result;
}

bool FTlsSocket::Handshake(FTimespan Timeout)
{
	double Deadline = FPlatformTime::Seconds() + Timeout.GetTotalSeconds();
	for (;;)
	{
		int Error;
		bool bNeedsFlush;
		{
			UE::TUniqueLock Lock{SslMutex};
			ERR_clear_error();
			Error = SSL_get_error(Ssl.Get(), SSL_do_handshake(Ssl.Get()));
			bNeedsFlush = NeedsFlush();
		}
		if (bNeedsFlush)
		{
			UE::TUniqueLock Lock{SendMutex};
			if (!Flush())
			{
				return false;
			}
		}
		switch (Error)
		{
			case SSL_ERROR_NONE:
				return true;
			case SSL_ERROR_WANT_READ:
			{
				double Remaining = Deadline - FPlatformTime::Seconds();
				if (Remaining <= 0 || !Socket->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromSeconds(Remaining)))
				{
					UE_LOGF(LogVerseVMSocketDebugger, Warning, "Verse VM debugger TLS handshake timed out.");
					return false;
				}
				if (Fill() != EFillResult::Filled)
				{
					return false;
				}
				break;
			}
			default:
				UE_LOGF(LogVerseVMSocketDebugger, Warning, "Verse VM debugger TLS handshake failed (%d): %ls", Error, *GetOpenSslErrors());
				return false;
		}
	}
}

bool FTlsSocket::Recv(uint8* Data, int32 Num, int32& BytesRead)
{
	for (;;)
	{
		int Result;
		int Error;
		bool bNeedsFlush;
		{
			UE::TUniqueLock Lock{SslMutex};
			ERR_clear_error();
			Result = SSL_read(Ssl.Get(), Data, Num);
			Error = SSL_get_error(Ssl.Get(), Result);
			bNeedsFlush = NeedsFlush();
		}
		if (bNeedsFlush)
		{
			UE::TUniqueLock Lock{SendMutex};
			if (!Flush())
			{
				return false;
			}
		}
		switch (Error)
		{
			case SSL_ERROR_NONE:
				BytesRead = Result;
				return true;
			case SSL_ERROR_ZERO_RETURN:
				BytesRead = 0;
				return true;
			case SSL_ERROR_WANT_READ:
				switch (Fill())
				{
					case EFillResult::Filled:
						break;
					case EFillResult::EndOfStream:
						// The connection closed without the TLS session being closed first.  Treat it as the end of the
						// stream.  Every message is length-prefixed, so one cut off partway still fails to be read rather than
						// being mistaken for whole.
						BytesRead = 0;
						return true;
					case EFillResult::Error:
						return false;
				}
				break;
			default:
				UE_LOGF(LogVerseVMSocketDebugger, Warning, "Verse VM debugger TLS read failed (%d): %ls", Error, *GetOpenSslErrors());
				return false;
		}
	}
}

bool FTlsSocket::Send(const uint8* Data, int32 Num, int32& BytesSent)
{
	UE::TUniqueLock SendLock{SendMutex};
	{
		UE::TUniqueLock SslLock{SslMutex};
		ERR_clear_error();
		auto Result = SSL_write(Ssl.Get(), Data, Num);
		auto Error = SSL_get_error(Ssl.Get(), Result);
		if (Error != SSL_ERROR_NONE)
		{
			UE_LOGF(LogVerseVMSocketDebugger, Warning, "Verse VM debugger TLS write failed (%d): %ls", Error, *GetOpenSslErrors());
			return false;
		}
		BytesSent = Result;
	}
	return Flush();
}

FTlsSocket::EFillResult FTlsSocket::Fill()
{
	uint8 Buffer[16 * 1024];
	int32 BytesRead;
	if (!Socket->Recv(Buffer, sizeof(Buffer), BytesRead))
	{
		return EFillResult::Error;
	}
	if (BytesRead == 0)
	{
		return EFillResult::EndOfStream;
	}
	UE::TUniqueLock Lock{SslMutex};
	if (BIO_write(SSL_get_rbio(Ssl.Get()), Buffer, BytesRead) != BytesRead)
	{
		return EFillResult::Error;
	}
	return EFillResult::Filled;
}

bool FTlsSocket::NeedsFlush() const
{
	return BIO_ctrl_pending(SSL_get_wbio(Ssl.Get())) != 0;
}

bool FTlsSocket::Flush()
{
	TArray<uint8> Buffer;
	{
		UE::TUniqueLock Lock{SslMutex};
		auto Pending = BIO_ctrl_pending(SSL_get_wbio(Ssl.Get()));
		if (Pending == 0)
		{
			return true;
		}
		Buffer.SetNumUninitialized(static_cast<int32>(Pending));
		if (BIO_read(SSL_get_wbio(Ssl.Get()), Buffer.GetData(), static_cast<int>(Pending)) != Pending)
		{
			return false;
		}
	}
	for (auto I = Buffer.GetData(), Last = I + Buffer.Num(); I != Last;)
	{
		int32 BytesSent;
		if (!Socket->Send(I, Last - I, BytesSent))
		{
			return false;
		}
		I += BytesSent;
	}
	return true;
}

#else

void FBioDeleter::operator()(bio_st*) const
{
}

void FSslDeleter::operator()(ssl_st*) const
{
}

void FSslContextDeleter::operator()(ssl_ctx_st*) const
{
}

TSharedPtr<FTlsContext> FTlsContext::Create()
{
	UE_LOGF(LogVerseVMSocketDebugger, Warning, "TLS is unavailable for the Verse VM debugger on this platform.");
	return nullptr;
}

TSharedPtr<FTlsContext> FTlsContext::Create(TConstArrayView<uint8>)
{
	return Create();
}

FTlsContext::FTlsContext(FUniqueSslContext SslContext, TArray<uint8> PreSharedKey)
	: SslContext{::MoveTemp(SslContext)}
	, PreSharedKey{::MoveTemp(PreSharedKey)}
{
}

FTlsContext::~FTlsContext() = default;

TUniquePtr<FTlsSocket> FTlsSocket::Accept(const TSharedRef<FTlsContext>&, FUniqueSocket, FTimespan)
{
	return nullptr;
}

bool FTlsSocket::Recv(uint8*, int32, int32&)
{
	return false;
}

bool FTlsSocket::Send(const uint8*, int32, int32&)
{
	return false;
}
#endif

FTlsSocket::FTlsSocket(TSharedRef<FTlsContext> Context, FUniqueSocket Socket, FUniqueSsl Ssl)
	: Context{::MoveTemp(Context)}
	, Socket{::MoveTemp(Socket)}
	, Ssl{::MoveTemp(Ssl)}
{
}

FTlsSocket::~FTlsSocket() = default;

void FTlsSocket::Shutdown()
{
	// As with `FSocket`, shutting down the socket unblocks a `Recv` or `Send` in progress on it.  `Ssl` is left alone,
	// since other threads may still be using it.
	(void)Socket->Shutdown(ESocketShutdownMode::ReadWrite);
}
} // namespace Verse::SocketDebugger

#endif
