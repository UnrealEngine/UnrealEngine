// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/UniquePtr.h"

#if USE_USD_SDK

#include "USDIncludesStart.h"
#include "pxr/pxr.h"
#include "USDIncludesEnd.h"

PXR_NAMESPACE_OPEN_SCOPE
	class SdfPayloadTypePolicy;
	template<typename T>
	class SdfListEditorProxy;
	using SdfPayloadsProxy = SdfListEditorProxy<SdfPayloadTypePolicy>;
PXR_NAMESPACE_CLOSE_SCOPE

#endif	  // #if USE_USD_SDK

namespace UE
{
	struct FSdfPayload;
	namespace Internal
	{
		class FSdfPayloadsProxyImpl;
	}

	/**
	 * Minimal pxr::SdfPayloadsProxy wrapper for Unreal that can be used from no-rtti modules.
	 */
	class FSdfPayloadsProxy
	{
	public:
		UNREALUSDWRAPPER_API FSdfPayloadsProxy();

		UNREALUSDWRAPPER_API FSdfPayloadsProxy(const FSdfPayloadsProxy& Other);
		UNREALUSDWRAPPER_API FSdfPayloadsProxy(FSdfPayloadsProxy&& Other);
		UNREALUSDWRAPPER_API ~FSdfPayloadsProxy();

		UNREALUSDWRAPPER_API FSdfPayloadsProxy& operator=(const FSdfPayloadsProxy& Other);
		UNREALUSDWRAPPER_API FSdfPayloadsProxy& operator=(FSdfPayloadsProxy&& Other);

		UNREALUSDWRAPPER_API explicit operator bool() const;

		// Auto conversion from/to pxr::SdfPayloadsProxy
	public:
#if USE_USD_SDK
		UNREALUSDWRAPPER_API explicit FSdfPayloadsProxy(const pxr::SdfPayloadsProxy& InSdfPayloadsProxy);
		UNREALUSDWRAPPER_API explicit FSdfPayloadsProxy(pxr::SdfPayloadsProxy&& InSdfPayloadsProxy);
		UNREALUSDWRAPPER_API FSdfPayloadsProxy& operator=(const pxr::SdfPayloadsProxy& InSdfPayloadsProxy);
		UNREALUSDWRAPPER_API FSdfPayloadsProxy& operator=(pxr::SdfPayloadsProxy&& InSdfPayloadsProxy);

		UNREALUSDWRAPPER_API operator pxr::SdfPayloadsProxy&();
		UNREALUSDWRAPPER_API operator const pxr::SdfPayloadsProxy&() const;
#endif	  // #if USE_USD_SDK

		  // Wrapped pxr::SdfPayloadsProxy functions, refer to the USD SDK documentation
	public:
		UNREALUSDWRAPPER_API TArray<FSdfPayload> GetAppliedItems() const;

	private:
		TUniquePtr<Internal::FSdfPayloadsProxyImpl> Impl;
	};
}	 // namespace UE
