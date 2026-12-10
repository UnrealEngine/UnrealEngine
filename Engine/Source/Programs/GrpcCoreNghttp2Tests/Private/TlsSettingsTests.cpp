// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// TLS settings of the socket byte transport, without a TLS listener (an in-process listener test is separate):
// - the context a handshake uses requires TLS 1.2 or later, disables TLS compression, offers only ECDHE + AEAD
//   suites for TLS 1.2 and installs the transport's verify callback;
// - the verify callback runs the engine certificate manager (ISslCertificateManager::VerifySslCertificates with
//   the target host) when WITH_SSL, so engine pinned keys and FSslCertificateDelegates::VerifySslCertificates
//   apply. Driven through X509_verify_cert on a store context built here (self-signed EC certificate trusted as
//   its own root), with the SSL ex-data OpenSSL sets during a real handshake.
// Each transport trusts a certificate made here (FGrpcConnectionPolicy::TrustedCaCertificatesPem): context creation
// fails closed without trusted roots, and some platforms (Android) have no roots OpenSSL can load by default.

#include "CoreMinimal.h"
#include "TestHarness.h"

#include "ByteTransport/FSocketByteTransport.h"
#include "GrpcCore/IGrpcTransport.h"
#include "Misc/ScopeExit.h"

#if WITH_SSL
#include "Interfaces/ISslCertificateManager.h"
#endif

#define UI UI_ST
#include "SslIncludes.h" // include instead of <openssl/...>; see the header
THIRD_PARTY_INCLUDES_START
#include <openssl/ec.h>
#include <openssl/objects.h>
THIRD_PARTY_INCLUDES_END
#undef UI

#include <catch2/catch_test_macros.hpp>

using namespace UE::Grpc;
using UE::Grpc::Nghttp2::FSocketByteTransport;

namespace
{
	// PEM text of Cert (empty on failure).
	FString ToPem(X509* Cert)
	{
		FString Pem;
		BIO* Bio = BIO_new(BIO_s_mem());
		if (Bio == nullptr)
		{
			return Pem;
		}
		if (PEM_write_bio_X509(Bio, Cert) == 1)
		{
			char* Data = nullptr;
			const long Length = BIO_get_mem_data(Bio, &Data);
			if (Data != nullptr && Length > 0)
			{
				Pem = FString::ConstructFromPtrSize(Data, int32(Length));
			}
		}
		BIO_free(Bio);
		return Pem;
	}

	// A TLS transport that trusts TrustedRoot, so its context has a root on every platform.
	TSharedRef<FSocketByteTransport> MakeTlsTransport(const FString& Host, X509* TrustedRoot)
	{
		FGrpcConnectionPolicy Policy;
		Policy.TrustedCaCertificatesPem = ToPem(TrustedRoot);
		return StaticCastSharedRef<FSocketByteTransport>(FSocketByteTransport::Create(Host, 443, Host, Policy));
	}

	// A self-signed P-256 certificate for CommonName, valid from an hour ago to an hour from now. Caller frees both.
	bool MakeSelfSignedCertificate(const char* CommonName, EVP_PKEY*& OutKey, X509*& OutCert)
	{
		OutKey = nullptr;
		OutCert = nullptr;
		EVP_PKEY_CTX* KeyContext = EVP_PKEY_CTX_new_id(EVP_PKEY_EC, nullptr);
		if (KeyContext == nullptr)
		{
			return false;
		}
		const bool bKey = EVP_PKEY_keygen_init(KeyContext) == 1 &&
			EVP_PKEY_CTX_set_ec_paramgen_curve_nid(KeyContext, NID_X9_62_prime256v1) == 1 &&
			EVP_PKEY_keygen(KeyContext, &OutKey) == 1;
		EVP_PKEY_CTX_free(KeyContext);
		if (!bKey)
		{
			return false;
		}
		X509* Cert = X509_new();
		if (Cert == nullptr)
		{
			return false;
		}
		X509_set_version(Cert, 2);
		ASN1_INTEGER_set(X509_get_serialNumber(Cert), 1);
		X509_gmtime_adj(X509_getm_notBefore(Cert), -3600);
		X509_gmtime_adj(X509_getm_notAfter(Cert), 3600);
		X509_set_pubkey(Cert, OutKey);
		X509_NAME* Name = X509_get_subject_name(Cert);
		X509_NAME_add_entry_by_txt(Name, "CN", MBSTRING_ASC, reinterpret_cast<const unsigned char*>(CommonName), -1, -1, 0);
		X509_set_issuer_name(Cert, Name);
		if (X509_sign(Cert, OutKey, EVP_sha256()) == 0)
		{
			X509_free(Cert);
			return false;
		}
		OutCert = Cert;
		return true;
	}

	// Verifies Cert against a store that trusts it, with the transport's callback, as a handshake on Ssl would.
	// Returns X509_verify_cert's result; OutError is the store context's error.
	int VerifyWithCallback(SSL* Ssl, X509* Cert, int& OutError)
	{
		X509_STORE* Store = X509_STORE_new();
		X509_STORE_add_cert(Store, Cert);
		X509_STORE_CTX* StoreContext = X509_STORE_CTX_new();
		X509_STORE_CTX_init(StoreContext, Store, Cert, nullptr);
		X509_STORE_CTX_set_ex_data(StoreContext, SSL_get_ex_data_X509_STORE_CTX_idx(), Ssl);
		X509_STORE_CTX_set_verify_cb(StoreContext, &FSocketByteTransport::VerifyCertificateCallback);
		const int Result = X509_verify_cert(StoreContext);
		OutError = X509_STORE_CTX_get_error(StoreContext);
		X509_STORE_CTX_free(StoreContext);
		X509_STORE_free(Store);
		return Result;
	}
}

TEST_CASE("GrpcCoreNghttp2::TLS context requires TLS 1.2, disables compression and offers only ECDHE AEAD suites", "[GrpcCoreNghttp2][Tls][MustPass]")
{
	EVP_PKEY* Key = nullptr;
	X509* Cert = nullptr;
	REQUIRE(MakeSelfSignedCertificate("grpc.test", Key, Cert));
	ON_SCOPE_EXIT { X509_free(Cert); EVP_PKEY_free(Key); };
	TSharedRef<FSocketByteTransport> Transport = MakeTlsTransport(TEXT("grpc.test"), Cert);
	SSL_CTX* Context = Transport->CreateContextForTest();
	REQUIRE(Context != nullptr);
	ON_SCOPE_EXIT { SSL_CTX_free(Context); };

	CHECK(SSL_CTX_get_min_proto_version(Context) == TLS1_2_VERSION);
	CHECK((SSL_CTX_get_options(Context) & SSL_OP_NO_COMPRESSION) != 0);
	CHECK(SSL_CTX_get_verify_mode(Context) == SSL_VERIFY_PEER);
	CHECK(SSL_CTX_get_verify_callback(Context) == &FSocketByteTransport::VerifyCertificateCallback);

	SSL* Ssl = SSL_new(Context);
	REQUIRE(Ssl != nullptr);
	ON_SCOPE_EXIT { SSL_free(Ssl); };
	STACK_OF(SSL_CIPHER)* Ciphers = SSL_get_ciphers(Ssl);
	REQUIRE(Ciphers != nullptr);
	int32 Tls12Suites = 0;
	for (int Index = 0; Index < sk_SSL_CIPHER_num(Ciphers); ++Index)
	{
		const SSL_CIPHER* Cipher = sk_SSL_CIPHER_value(Ciphers, Index);
		if (SSL_CIPHER_get_kx_nid(Cipher) == NID_kx_any)
		{
			continue; // a TLS 1.3 suite (all AEAD; key exchange is negotiated separately)
		}
		++Tls12Suites;
		INFO(SSL_CIPHER_get_name(Cipher));
		CHECK(SSL_CIPHER_is_aead(Cipher) == 1);
		CHECK(SSL_CIPHER_get_kx_nid(Cipher) == NID_kx_ecdhe);
	}
	CHECK(Tls12Suites > 0);
}

TEST_CASE("GrpcCoreNghttp2::TLS verify callback applies the engine certificate manager for the target host", "[GrpcCoreNghttp2][Tls][MustPass]")
{
	EVP_PKEY* Key = nullptr;
	X509* Cert = nullptr;
	REQUIRE(MakeSelfSignedCertificate("grpc.test", Key, Cert));
	ON_SCOPE_EXIT { X509_free(Cert); EVP_PKEY_free(Key); };
	TSharedRef<FSocketByteTransport> Transport = MakeTlsTransport(TEXT("grpc.test"), Cert);
	SSL_CTX* Context = Transport->CreateContextForTest();
	REQUIRE(Context != nullptr);
	ON_SCOPE_EXIT { SSL_CTX_free(Context); };
	SSL* Ssl = SSL_new(Context);
	REQUIRE(Ssl != nullptr);
	ON_SCOPE_EXIT { SSL_free(Ssl); };

	SECTION("a handshake that is not one of ours is refused")
	{
		int Error = 0;
		CHECK(VerifyWithCallback(Ssl, Cert, Error) == 0); // no app data on the SSL
		CHECK(Error == X509_V_ERR_APPLICATION_VERIFICATION);
		CHECK(Transport->GetVerifyCallbackCountForTest() == 0);
	}

	SSL_set_app_data(Ssl, &Transport.Get());

#if WITH_SSL
	FString SeenDomain;
	bool bAccept = true;
	FSslCertificateDelegates::VerifySslCertificates.BindLambda(
		[&SeenDomain, &bAccept](const FString& Domain, const TArray<FSslCertificateDelegates::FCertInfo>& /*Certs*/)
		{
			SeenDomain = Domain;
			return bAccept;
		});
	ON_SCOPE_EXIT { FSslCertificateDelegates::VerifySslCertificates.Unbind(); };

	SECTION("accepted by the engine checks")
	{
		int Error = 0;
		CHECK(VerifyWithCallback(Ssl, Cert, Error) == 1);
		CHECK(Error == X509_V_OK);
		CHECK(SeenDomain == TEXT("grpc.test"));
		CHECK(Transport->GetVerifyCallbackCountForTest() == 1); // once, for the leaf
	}

	SECTION("rejected by the engine checks")
	{
		bAccept = false;
		int Error = 0;
		CHECK(VerifyWithCallback(Ssl, Cert, Error) == 0);
		CHECK(Error == X509_V_ERR_CERT_UNTRUSTED);
		CHECK(SeenDomain == TEXT("grpc.test"));
	}
#else
	SECTION("accepted (no engine certificate manager without WITH_SSL)")
	{
		int Error = 0;
		CHECK(VerifyWithCallback(Ssl, Cert, Error) == 1);
		CHECK(Transport->GetVerifyCallbackCountForTest() == 1);
	}
#endif
}
