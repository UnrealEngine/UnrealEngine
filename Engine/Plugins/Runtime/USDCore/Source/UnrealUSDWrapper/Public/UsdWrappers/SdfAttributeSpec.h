// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/UniquePtr.h"

#if USE_USD_SDK

#include "USDIncludesStart.h"
#include "pxr/pxr.h"
#include "USDIncludesEnd.h"

PXR_NAMESPACE_OPEN_SCOPE
	class SdfAttributeSpec;
	template<class T>
	class SdfHandle;
	using SdfAttributeSpecHandle = SdfHandle<SdfAttributeSpec>;
PXR_NAMESPACE_CLOSE_SCOPE

#endif	  // #if USE_USD_SDK

namespace UE
{
	class FVtValue;

	namespace Internal
	{
		class FSdfAttributeSpecImpl;
	}

	/**
	 * Minimal pxr::SdfAttributeSpecHandle wrapper for Unreal that can be used from no-rtti modules.
	 */
	class FSdfAttributeSpec
	{
	public:
		UNREALUSDWRAPPER_API FSdfAttributeSpec();

		UNREALUSDWRAPPER_API FSdfAttributeSpec(const FSdfAttributeSpec& Other);
		UNREALUSDWRAPPER_API FSdfAttributeSpec(FSdfAttributeSpec&& Other);
		UNREALUSDWRAPPER_API ~FSdfAttributeSpec();

		UNREALUSDWRAPPER_API FSdfAttributeSpec& operator=(const FSdfAttributeSpec& Other);
		UNREALUSDWRAPPER_API FSdfAttributeSpec& operator=(FSdfAttributeSpec&& Other);

		UNREALUSDWRAPPER_API bool operator==(const FSdfAttributeSpec& Other) const;
		UNREALUSDWRAPPER_API bool operator!=(const FSdfAttributeSpec& Other) const;

		UNREALUSDWRAPPER_API explicit operator bool() const;

		// Auto conversion from/to pxr::SdfAttributeSpecHandle
	public:
#if USE_USD_SDK
		UNREALUSDWRAPPER_API explicit FSdfAttributeSpec(const pxr::SdfAttributeSpecHandle& InSdfAttributeSpecHandle);
		UNREALUSDWRAPPER_API explicit FSdfAttributeSpec(pxr::SdfAttributeSpecHandle&& InSdfAttributeSpecHandle);
		UNREALUSDWRAPPER_API FSdfAttributeSpec& operator=(const pxr::SdfAttributeSpecHandle& InSdfAttributeSpecHandle);
		UNREALUSDWRAPPER_API FSdfAttributeSpec& operator=(pxr::SdfAttributeSpecHandle&& InSdfAttributeSpecHandle);

		UNREALUSDWRAPPER_API operator pxr::SdfAttributeSpecHandle&();
		UNREALUSDWRAPPER_API operator const pxr::SdfAttributeSpecHandle&() const;
#endif	  // #if USE_USD_SDK

		  // Wrapped pxr::SdfAttributeSpec functions, refer to the USD SDK documentation
	public:
		UNREALUSDWRAPPER_API UE::FVtValue GetDefaultValue() const;
		UNREALUSDWRAPPER_API bool SetDefaultValue(const UE::FVtValue& Value);

		UNREALUSDWRAPPER_API FString GetName() const;

	private:
		TUniquePtr<Internal::FSdfAttributeSpecImpl> Impl;
	};
}	 // namespace UE
