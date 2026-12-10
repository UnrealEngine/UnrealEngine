// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Misc/Optional.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"

#include "UnrealUSDWrapper.h"
#include "UsdWrappers/ForwardDeclarations.h"

#if USE_USD_SDK
#include "USDIncludesStart.h"
#include "pxr/pxr.h"
#include "USDIncludesEnd.h"

PXR_NAMESPACE_OPEN_SCOPE
	class UsdPrim;
PXR_NAMESPACE_CLOSE_SCOPE
#endif	  // #if USE_USD_SDK

namespace UE
{
	class FPcpPrimIndex;
	class FSdfPath;
	class FSdfPrimSpec;
	class FUsdAttribute;
	class FUsdPayloads;
	class FUsdReferences;
	class FUsdRelationship;
	class FUsdVariantSet;
	class FUsdVariantSets;
	class FVtValue;

	namespace Internal
	{
		class FUsdPrimImpl;
	}

	/** Corresponds to pxr::SdfSpecifier, refer to the USD SDK documentation */
	enum class ESdfSpecifier
	{
		Def,	  // Defines a concrete prim
		Over,	  // Overrides an existing prim
		Class,	  // Defines an abstract prim
		Num		  // The number of specifiers
	};

	/**
	 * Minimal pxr::UsdPrim wrapper for Unreal that can be used from no-rtti modules.
	 */
	class FUsdPrim
	{
	public:
		UNREALUSDWRAPPER_API FUsdPrim();

		UNREALUSDWRAPPER_API FUsdPrim(const FUsdPrim& Other);
		UNREALUSDWRAPPER_API FUsdPrim(FUsdPrim&& Other);
		UNREALUSDWRAPPER_API ~FUsdPrim();

		UNREALUSDWRAPPER_API FUsdPrim& operator=(const FUsdPrim& Other);
		UNREALUSDWRAPPER_API FUsdPrim& operator=(FUsdPrim&& Other);

		UNREALUSDWRAPPER_API bool operator==(const FUsdPrim& Other) const;
		UNREALUSDWRAPPER_API bool operator!=(const FUsdPrim& Other) const;

		UNREALUSDWRAPPER_API explicit operator bool() const;

		// Auto conversion from/to pxr::UsdPrim
	public:
#if USE_USD_SDK
		UNREALUSDWRAPPER_API explicit FUsdPrim(const pxr::UsdPrim& InUsdPrim);
		UNREALUSDWRAPPER_API explicit FUsdPrim(pxr::UsdPrim&& InUsdPrim);
		UNREALUSDWRAPPER_API FUsdPrim& operator=(const pxr::UsdPrim& InUsdPrim);
		UNREALUSDWRAPPER_API FUsdPrim& operator=(pxr::UsdPrim&& InUsdPrim);

		UNREALUSDWRAPPER_API operator pxr::UsdPrim&();
		UNREALUSDWRAPPER_API operator const pxr::UsdPrim&() const;
#endif	  // #if USE_USD_SDK

		  // Wrapped pxr::UsdObject functions, refer to the USD SDK documentation
	public:
		UNREALUSDWRAPPER_API bool GetMetadata(const TCHAR* Key, UE::FVtValue& Value) const;
		UNREALUSDWRAPPER_API bool HasMetadata(const TCHAR* Key) const;
		UNREALUSDWRAPPER_API bool SetMetadata(const TCHAR* Key, const UE::FVtValue& Value) const;
		UNREALUSDWRAPPER_API bool ClearMetadata(const TCHAR* Key) const;
		UNREALUSDWRAPPER_API TMap<FString, UE::FVtValue> GetAllMetadata() const;
		UNREALUSDWRAPPER_API TMap<FString, UE::FVtValue> GetAllAuthoredMetadata() const;

		UNREALUSDWRAPPER_API FString GetDisplayName() const;
		UNREALUSDWRAPPER_API bool SetDisplayName(const FString& Name) const;
		UNREALUSDWRAPPER_API bool ClearDisplayName() const;
		UNREALUSDWRAPPER_API bool HasAuthoredDisplayName() const;

		// Wrapped pxr::UsdPrim functions, refer to the USD SDK documentation
	public:
		UNREALUSDWRAPPER_API bool SetSpecifier(ESdfSpecifier Specifier);

		UNREALUSDWRAPPER_API bool IsActive() const;
		UNREALUSDWRAPPER_API bool SetActive(bool bActive);

		UNREALUSDWRAPPER_API bool IsValid() const;
		UNREALUSDWRAPPER_API bool IsPseudoRoot() const;
		UNREALUSDWRAPPER_API bool IsModel() const;
		UNREALUSDWRAPPER_API bool IsDefined() const;
		UNREALUSDWRAPPER_API bool IsGroup() const;

		UNREALUSDWRAPPER_API TArray<FName> GetAppliedSchemas() const;

		UNREALUSDWRAPPER_API bool IsA(FName SchemaIdentifier) const;
		UNREALUSDWRAPPER_API bool HasAPI(FName SchemaIdentifier) const;
		UNREALUSDWRAPPER_API bool HasAPI(FName SchemaIdentifier, FName InstanceName) const;

		UNREALUSDWRAPPER_API bool CanApplyAPI(FName SchemaIdentifier, FString* OutWhyNot = nullptr) const;
		UNREALUSDWRAPPER_API bool CanApplyAPI(FName SchemaIdentifier, FName InstanceName, FString* OutWhyNot = nullptr) const;

		UNREALUSDWRAPPER_API bool ApplyAPI(FName SchemaIdentifier) const;
		UNREALUSDWRAPPER_API bool ApplyAPI(FName SchemaIdentifier, FName InstanceName) const;

		UNREALUSDWRAPPER_API bool RemoveAPI(FName SchemaIdentifier) const;
		UNREALUSDWRAPPER_API bool RemoveAPI(FName SchemaIdentifier, FName InstanceName) const;

		UNREALUSDWRAPPER_API const FSdfPath GetPrimPath() const;
		UNREALUSDWRAPPER_API FUsdStage GetStage() const;

		UNREALUSDWRAPPER_API FName GetName() const;

		UNREALUSDWRAPPER_API FName GetTypeName() const;
		UNREALUSDWRAPPER_API bool SetTypeName(FName TypeName) const;
		UNREALUSDWRAPPER_API bool ClearTypeName() const;
		UNREALUSDWRAPPER_API bool HasAuthoredTypeName() const;

		UNREALUSDWRAPPER_API FUsdPrim GetParent() const;

		UNREALUSDWRAPPER_API TArray<FUsdPrim> GetChildren() const;
		UNREALUSDWRAPPER_API TArray<FUsdPrim> GetFilteredChildren(bool bTraverseInstanceProxies) const;

		UNREALUSDWRAPPER_API FUsdVariantSets GetVariantSets() const;
		UNREALUSDWRAPPER_API FUsdVariantSet GetVariantSet(const FString& VariantSetName) const;
		UNREALUSDWRAPPER_API bool HasVariantSets() const;

		UNREALUSDWRAPPER_API FUsdPayloads GetPayloads() const;
		UNREALUSDWRAPPER_API bool HasAuthoredPayloads() const;
		UNREALUSDWRAPPER_API bool IsLoaded() const;
		UNREALUSDWRAPPER_API void Load(EUsdLoadPolicy Policy = EUsdLoadPolicy::UsdLoadWithDescendants);
		UNREALUSDWRAPPER_API void Unload();

		UNREALUSDWRAPPER_API FUsdReferences GetReferences() const;
		UNREALUSDWRAPPER_API bool HasAuthoredReferences() const;

		UNREALUSDWRAPPER_API TArray<FSdfPrimSpec> GetPrimStack() const;

		UNREALUSDWRAPPER_API FPcpPrimIndex GetPrimIndex() const;
		UNREALUSDWRAPPER_API FPcpPrimIndex ComputeExpandedPrimIndex() const;

		UNREALUSDWRAPPER_API bool RemoveProperty(FName PropName) const;

		UNREALUSDWRAPPER_API FUsdAttribute CreateAttribute(const TCHAR* AttrName, FName TypeName) const;
		UNREALUSDWRAPPER_API TArray<FUsdAttribute> GetAttributes() const;
		UNREALUSDWRAPPER_API FUsdAttribute GetAttribute(const TCHAR* AttrName) const;
		UNREALUSDWRAPPER_API bool HasAttribute(const TCHAR* AttrName) const;

		UNREALUSDWRAPPER_API FUsdRelationship CreateRelationship(const TCHAR* RelName, bool bCustom = true) const;
		UNREALUSDWRAPPER_API TArray<FUsdRelationship> GetRelationships() const;
		UNREALUSDWRAPPER_API FUsdRelationship GetRelationship(const TCHAR* RelationshipName) const;
		UNREALUSDWRAPPER_API bool HasRelationship(const TCHAR* RelName) const;

		UNREALUSDWRAPPER_API bool IsInstanceable() const;
		UNREALUSDWRAPPER_API bool SetInstanceable(bool bInstanceable) const;
		UNREALUSDWRAPPER_API bool ClearInstanceable() const;
		UNREALUSDWRAPPER_API bool HasAuthoredInstanceable() const;
		UNREALUSDWRAPPER_API bool IsInstance() const;
		UNREALUSDWRAPPER_API bool IsInstanceProxy() const;
		UNREALUSDWRAPPER_API bool IsPrototype() const;
		UNREALUSDWRAPPER_API bool IsInPrototype() const;
		UNREALUSDWRAPPER_API FUsdPrim GetPrototype() const;
		UNREALUSDWRAPPER_API FUsdPrim GetPrimInPrototype() const;
		UNREALUSDWRAPPER_API TArray<FUsdPrim> GetInstances() const;
		static UNREALUSDWRAPPER_API bool IsPrototypePath(const FSdfPath& Path);
		static UNREALUSDWRAPPER_API bool IsPathInPrototype(const FSdfPath& Path);

	private:
		TUniquePtr<Internal::FUsdPrimImpl> Impl;
	};
}	 // namespace UE
