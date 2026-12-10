// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/UniquePtr.h"

#if USE_USD_SDK

#include "USDIncludesStart.h"
#include "pxr/pxr.h"
#include "USDIncludesEnd.h"

PXR_NAMESPACE_OPEN_SCOPE
	class PcpNodeRef;
PXR_NAMESPACE_CLOSE_SCOPE

#endif	  // #if USE_USD_SDK

namespace UE
{
	class FSdfPath;
	class FPcpLayerStack;
	class FPcpMapExpression;
	namespace Internal
	{
		class FPcpNodeRefImpl;
	}

	/** Analogous to pxr::PcpArcType */
	enum class EPcpArcType
	{
		PcpArcTypeRoot,
		PcpArcTypeInherit,
		PcpArcTypeVariant,
		PcpArcTypeRelocate,
		PcpArcTypeReference,
		PcpArcTypePayload,
		PcpArcTypeSpecialize,

		PcpNumArcTypes
	};

	/**
	 * Minimal pxr::PcpNodeRef wrapper for Unreal that can be used from no-rtti modules.
	 */
	class FPcpNodeRef
	{
	public:
		UNREALUSDWRAPPER_API FPcpNodeRef();

		UNREALUSDWRAPPER_API FPcpNodeRef(const FPcpNodeRef& Other);
		UNREALUSDWRAPPER_API FPcpNodeRef(FPcpNodeRef&& Other);
		UNREALUSDWRAPPER_API ~FPcpNodeRef();

		UNREALUSDWRAPPER_API FPcpNodeRef& operator=(const FPcpNodeRef& Other);
		UNREALUSDWRAPPER_API FPcpNodeRef& operator=(FPcpNodeRef&& Other);

		UNREALUSDWRAPPER_API bool operator==(const FPcpNodeRef& Other) const;
		UNREALUSDWRAPPER_API bool operator!=(const FPcpNodeRef& Other) const;

		UNREALUSDWRAPPER_API explicit operator bool() const;

		// Auto conversion from/to pxr::PcpNodeRef
	public:
#if USE_USD_SDK
		UNREALUSDWRAPPER_API explicit FPcpNodeRef(const pxr::PcpNodeRef& InPcpNodeRef);
		UNREALUSDWRAPPER_API explicit FPcpNodeRef(pxr::PcpNodeRef&& InPcpNodeRef);
		UNREALUSDWRAPPER_API FPcpNodeRef& operator=(const pxr::PcpNodeRef& InPcpNodeRef);
		UNREALUSDWRAPPER_API FPcpNodeRef& operator=(pxr::PcpNodeRef&& InPcpNodeRef);

		UNREALUSDWRAPPER_API operator pxr::PcpNodeRef&();
		UNREALUSDWRAPPER_API operator const pxr::PcpNodeRef&() const;
#endif	  // #if USE_USD_SDK

		  // Wrapped pxr::PcpNodeRef functions, refer to the USD SDK documentation
	public:
		UNREALUSDWRAPPER_API EPcpArcType GetArcType() const;
		UNREALUSDWRAPPER_API FPcpNodeRef GetParentNode() const;
		UNREALUSDWRAPPER_API FPcpMapExpression GetMapToParent() const;
		UNREALUSDWRAPPER_API FPcpMapExpression GetMapToRoot() const;
		UNREALUSDWRAPPER_API FSdfPath GetPath() const;
		UNREALUSDWRAPPER_API FPcpLayerStack GetLayerStack() const;

	private:
		TUniquePtr<Internal::FPcpNodeRefImpl> Impl;
	};
}	 // namespace UE
