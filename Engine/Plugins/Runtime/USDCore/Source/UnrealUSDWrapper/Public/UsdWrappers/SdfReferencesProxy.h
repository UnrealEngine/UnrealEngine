// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/UniquePtr.h"

#if USE_USD_SDK

#include "USDIncludesStart.h"
#include "pxr/pxr.h"
#include "USDIncludesEnd.h"

PXR_NAMESPACE_OPEN_SCOPE
	class SdfReferenceTypePolicy;
	template<typename T>
	class SdfListEditorProxy;
	using SdfReferencesProxy = SdfListEditorProxy<SdfReferenceTypePolicy>;
PXR_NAMESPACE_CLOSE_SCOPE

#endif	  // #if USE_USD_SDK

namespace UE
{
	struct FSdfReference;
	namespace Internal
	{
		class FSdfReferencesProxyImpl;
	}

	/**
	 * Minimal pxr::SdfReferencesProxy wrapper for Unreal that can be used from no-rtti modules.
	 */
	class FSdfReferencesProxy
	{
	public:
		UNREALUSDWRAPPER_API FSdfReferencesProxy();

		UNREALUSDWRAPPER_API FSdfReferencesProxy(const FSdfReferencesProxy& Other);
		UNREALUSDWRAPPER_API FSdfReferencesProxy(FSdfReferencesProxy&& Other);
		UNREALUSDWRAPPER_API ~FSdfReferencesProxy();

		UNREALUSDWRAPPER_API FSdfReferencesProxy& operator=(const FSdfReferencesProxy& Other);
		UNREALUSDWRAPPER_API FSdfReferencesProxy& operator=(FSdfReferencesProxy&& Other);

		UNREALUSDWRAPPER_API explicit operator bool() const;

		// Auto conversion from/to pxr::SdfReferencesProxy
	public:
#if USE_USD_SDK
		UNREALUSDWRAPPER_API explicit FSdfReferencesProxy(const pxr::SdfReferencesProxy& InSdfReferencesProxy);
		UNREALUSDWRAPPER_API explicit FSdfReferencesProxy(pxr::SdfReferencesProxy&& InSdfReferencesProxy);
		UNREALUSDWRAPPER_API FSdfReferencesProxy& operator=(const pxr::SdfReferencesProxy& InSdfReferencesProxy);
		UNREALUSDWRAPPER_API FSdfReferencesProxy& operator=(pxr::SdfReferencesProxy&& InSdfReferencesProxy);

		UNREALUSDWRAPPER_API operator pxr::SdfReferencesProxy&();
		UNREALUSDWRAPPER_API operator const pxr::SdfReferencesProxy&() const;
#endif	  // #if USE_USD_SDK

		  // Wrapped pxr::SdfReferencesProxy functions, refer to the USD SDK documentation
	public:
		UNREALUSDWRAPPER_API TArray<FSdfReference> GetAppliedItems() const;

	private:
		TUniquePtr<Internal::FSdfReferencesProxyImpl> Impl;
	};
}	 // namespace UE
