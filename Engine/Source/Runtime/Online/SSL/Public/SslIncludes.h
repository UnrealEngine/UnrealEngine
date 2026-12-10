// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

/**
 * Include this instead of including <openssl/...> headers directly.
 *
 * It exists because including OpenSSL correctly needs two pieces of knowledge
 * that are easy to get wrong and otherwise end up copy-pasted into every call
 * site:
 *
 * 1. <windows.h> ordering. OpenSSL 3's <openssl/ssl.h> reaches <windows.h>
 *    indirectly - it includes e_ostime.h, which on Windows includes
 *    <winsock2.h>, which includes <windows.h>. Arriving that way skips
 *    everything the engine normally puts around that header: NOMINMAX is never
 *    defined and the #undefs in PostWindowsApi.h never run, so max() and
 *    GetObject() survive as macros and break whatever is compiled next. In a
 *    unity build that is some unrelated file further down the same blob, so the
 *    error surfaces far from its cause and is a thoroughly confusing thing to
 *    track down. Pulling <windows.h> in the engine's way first reduces OpenSSL's
 *    own include to a no-op. OpenSSL 1.1.1 had no e_ostime.h, so this only
 *    started mattering with 3.x.
 *
 * 2. THIRD_PARTY_INCLUDES_START/END, to suppress warnings from third-party code.
 *
 * What this header deliberately does NOT do is rename OpenSSL's UI type. Call
 * sites keep their own "#define UI UI_ST" / "#undef UI" around this include, as
 * every other OpenSSL call site in the codebase does. That rename exists because
 * OpenSSL declares "typedef struct ui_st UI;" (openssl/types.h) at global scope
 * while the engine declares "namespace UI" (UObject/ObjectMacros.h, the keyword
 * namespace for UINTERFACE), which reaches almost every translation unit through
 * CoreUObject - a namespace and a typedef of the same name cannot coexist.
 *
 * The matching #undef is not optional. Game code uses bare UI as a reflection
 * category, as in UPROPERTY(..., Category = UI), so a UI macro left defined
 * would silently rewrite those to Category = UI_ST - and in a unity build it
 * would do so for every file after it in the same blob. Keeping the define
 * visible and tightly scoped at the call site is the point, not an accident.
 *
 * Finally, this covers only OpenSSL, and is deliberately kept out of Ssl.h. Most
 * files that want the engine's SSL API have no interest in OpenSSL itself, and
 * folding the two together would drag <windows.h> and the OpenSSL headers into
 * all of them. It would also parse those headers without the UI rename in files
 * that do not perform it, which leaves the outcome dependent on unity blob
 * ordering. The engine's own SSL headers pull in no OpenSSL and have no ordering
 * requirement, so include Ssl.h directly where you need the UE API.
 */

// Only when the including module links the engine's OpenSSL module, which defines
// WITH_OPENSSL_MODULE for its dependents. On platforms where the SSL module itself
// does not (WITH_SSL is 0 there), "#include <openssl/...>" would otherwise resolve
// to whatever OpenSSL the platform SDK ships - a different library, and one whose
// headers may not even compile on their own. Modules that link OpenSSL directly on
// such a platform still get it.
//
// So in a module without an OpenSSL dependency this header is empty, and OpenSSL
// types come out undeclared. The fix for that is the dependency
// (AddEngineThirdPartyPrivateStaticDependencies(Target, "OpenSSL")), not a direct
// <openssl/...> include.
#if defined(WITH_OPENSSL_MODULE) && WITH_OPENSSL_MODULE

// Every platform whose OpenSSL is a Windows build, including those where
// PLATFORM_WINDOWS is 0.
#if PLATFORM_MICROSOFT
#include "Microsoft/WindowsHWrapper.h"
#endif

THIRD_PARTY_INCLUDES_START
// IWYU pragma: begin_keep
// ssl.h first: it is the one that reaches <windows.h>, and keeping it at the top
// means the rest are already covered no matter how this list grows.
#include <openssl/ssl.h>
#include <openssl/bio.h>
#include <openssl/crypto.h>
#include <openssl/dtls1.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/ossl_typ.h>
#include <openssl/pem.h>
#include <openssl/sha.h>
#include <openssl/x509.h>
#include <openssl/x509_vfy.h>
// IWYU pragma: end_keep
THIRD_PARTY_INCLUDES_END

#endif // WITH_OPENSSL_MODULE
