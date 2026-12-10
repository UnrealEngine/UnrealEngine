// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"

#include "UsdWrappers/ForwardDeclarations.h"

#if USE_USD_SDK
#include "USDIncludesStart.h"
#include "pxr/pxr.h"
#include "USDIncludesEnd.h"

PXR_NAMESPACE_OPEN_SCOPE
	class SdfPrimSpec;
	template<class T>
	class SdfHandle;
	using SdfPrimSpecHandle = SdfHandle<SdfPrimSpec>;
PXR_NAMESPACE_CLOSE_SCOPE
#endif	  // #if USE_USD_SDK

namespace UE
{
	class FSdfAttributeSpec;
	class FSdfPath;
	class FSdfPayloadsProxy;
	class FSdfReferencesProxy;

	namespace Internal
	{
		class FSdfPrimSpecImpl;
	}

	/** Corresponds to pxr::SdfSpecType, refer to the USD SDK documentation */
	enum class ESdfSpecType
	{
		SdfSpecTypeUnknown = 0,
		SdfSpecTypeAttribute,
		SdfSpecTypeConnection,
		SdfSpecTypeExpression,
		SdfSpecTypeMapper,
		SdfSpecTypeMapperArg,
		SdfSpecTypePrim,
		SdfSpecTypePseudoRoot,
		SdfSpecTypeRelationship,
		SdfSpecTypeRelationshipTarget,
		SdfSpecTypeVariant,
		SdfSpecTypeVariantSet,

		SdfNumSpecTypes
	};

	/**
	 * Minimal pxr::SdfPrimSpecHandle wrapper for Unreal that can be used from no-rtti modules.
	 */
	class FSdfPrimSpec
	{
	public:
		UNREALUSDWRAPPER_API FSdfPrimSpec();

		UNREALUSDWRAPPER_API FSdfPrimSpec(const FSdfPrimSpec& Other);
		UNREALUSDWRAPPER_API FSdfPrimSpec(FSdfPrimSpec&& Other);
		UNREALUSDWRAPPER_API ~FSdfPrimSpec();

		UNREALUSDWRAPPER_API FSdfPrimSpec& operator=(const FSdfPrimSpec& Other);
		UNREALUSDWRAPPER_API FSdfPrimSpec& operator=(FSdfPrimSpec&& Other);

		UNREALUSDWRAPPER_API bool operator==(const FSdfPrimSpec& Other) const;
		UNREALUSDWRAPPER_API bool operator!=(const FSdfPrimSpec& Other) const;

		UNREALUSDWRAPPER_API explicit operator bool() const;

		// Auto conversion from/to pxr::SdfPrimSpecHandle
	public:
#if USE_USD_SDK
		UNREALUSDWRAPPER_API explicit FSdfPrimSpec(const pxr::SdfPrimSpecHandle& InSdfPrimSpec);
		UNREALUSDWRAPPER_API explicit FSdfPrimSpec(pxr::SdfPrimSpecHandle&& InSdfPrimSpec);
		UNREALUSDWRAPPER_API FSdfPrimSpec& operator=(const pxr::SdfPrimSpecHandle& InSdfPrimSpec);
		UNREALUSDWRAPPER_API FSdfPrimSpec& operator=(pxr::SdfPrimSpecHandle&& InSdfPrimSpec);

		UNREALUSDWRAPPER_API operator pxr::SdfPrimSpecHandle&();
		UNREALUSDWRAPPER_API operator const pxr::SdfPrimSpecHandle&() const;
#endif	  // #if USE_USD_SDK

		  // Wrapped pxr::SdfPrimSpecHandle functions, refer to the USD SDK documentation
	public:
		UNREALUSDWRAPPER_API ESdfSpecType GetSpecType() const;
		UNREALUSDWRAPPER_API FSdfLayerWeak GetLayer() const;
		UNREALUSDWRAPPER_API FSdfPath GetPath() const;

		UNREALUSDWRAPPER_API FSdfPrimSpec GetRealNameParent() const;
		UNREALUSDWRAPPER_API bool RemoveNameChild(const FSdfPrimSpec& Child);

		UNREALUSDWRAPPER_API UE::FSdfAttributeSpec GetAttributeAtPath(const UE::FSdfPath& Path) const;

		UNREALUSDWRAPPER_API FSdfPayloadsProxy GetPayloadList() const;
		UNREALUSDWRAPPER_API FSdfReferencesProxy GetReferenceList() const;

		UNREALUSDWRAPPER_API FName GetTypeName() const;
		UNREALUSDWRAPPER_API FName GetName() const;

	private:
		TUniquePtr<Internal::FSdfPrimSpecImpl> Impl;
	};
}	 // namespace UE
