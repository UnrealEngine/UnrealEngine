// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/TVariant.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ScriptMacros.h"

#include "OverriddenPropertySet.generated.h"

#define UE_API COREUOBJECT_API

COREUOBJECT_API DECLARE_LOG_CATEGORY_EXTERN(LogOverridableObject, Warning, All);

struct FOverridableObjectArrayOverrides
{	
	COREUOBJECT_API FOverridableObjectArrayOverrides();

	// Returned during loading
	TArray<UObject*> Added;
	TArray<UObject*> RemovedArchetypes; // Ptr to the Archetype of the removed object  
	
	// Objects that are present in the array (inherited from the archetype or wholly replaced) 
	// and that are not the result of an Add/Remove  (see next enum for a specific interpretation)
	TArray<UObject*> Objects; 
	
	// Indicates the override operation for the Objects in the previous array 
	EOverriddenPropertyOperation ObjectsOperation;
};

struct FArchiveSerializedPropertyChain;

struct FOverridableSerializationLogicInternalAdapter;
/*
 *************************************************************************************
 * Overridable serialization is experimental, not supported and use at your own risk *
 *************************************************************************************
 * Scope responsible to control overridable serialization logic.
 */
struct FOverridableSerializationLogic
{
public:
	
	enum class ECapabilities : uint32
	{
		None = 0,
		// Enables serialization of override state into and from T3D
		T3DSerialization = 1 << 0,
		// Enables shadow serialization of subobject, any saved data can be skipped at load time unless loading in loose property or in a placeholder.
		// This will keep reference to subobjects that might contain overrides.
		SubObjectsShadowSerialization = 1 << 1,
		All = T3DSerialization | SubObjectsShadowSerialization
	};
	
	FRIEND_ENUM_CLASS_FLAGS(FOverridableSerializationLogic::ECapabilities)

	/**
	 * Call to enable overridable serialization and to set the overridden properties of the current serialized object
	 * Note this is not re-entrant and it stores information in a thread local storage
	 * @param InOverriddenProperties of the current serializing object */
	inline static void Enable(FOverriddenPropertySet* InOverriddenProperties)
	{
		checkf(!bUseOverridableSerialization, TEXT("Nobody should use this method if overridable serialization is already enabled"));
		bUseOverridableSerialization = true;
		OverriddenProperties = InOverriddenProperties;
	}

	/**
	 * Call to disable overridable serialization
	 * Note this is not re-entrant and it stores information in a thread local storage */
	inline static void Disable()
	{
		checkf(bUseOverridableSerialization, TEXT("Expecting overridable serialization to be already enabled"));
		OverriddenProperties = nullptr;
		bUseOverridableSerialization = false;
	}

	/**
	 * Called during the serialization of an object to know to know if it should do overridden serialization logic
	 * @return true if the overridable serialization is enabled on the current serializing object */
	inline static bool IsEnabled()
	{
		return bUseOverridableSerialization;
	}

	
	/**
	 * Used to enable override features selectively during development
	 * Capabilities driven by CVars
	 */
	COREUOBJECT_API static bool HasCapabilities(ECapabilities InCapabilities);

	/**
	 * Call during the serialization of an object to get its overriden properties
	 * Note: Expects the current serialized object to use overridable serialization
	 * Note this is not re-entrant and it stores information in a thread local storage
	 * @return the overridden properties of the current object being serialized */
	inline static FOverriddenPropertySet* GetOverriddenProperties()
	{
		return OverriddenProperties;
	}

	/**
	 * Call during the serialization of an object to get its overriden properties
	 * Note: Expects the current serialized object to use overridable serialization
	 * Note this is not re-entrant and it stores information in a thread local storage
	 * @return the overridden properties of the current object being serialized */
	COREUOBJECT_API static FOverriddenPropertySet* GetOverriddenPropertiesSlow();

	/**
	 * Retrieve from the Archive and the current property the overridden property operation to know if it has to be serialized or not
	 * @param Ar currently being used to serialize the current object (will be used to retrieve the current property serialized path)
	 * @param Property the property about to be serialized, can be null
	 * @param DataPtr to the memory of that property
	 * @param DefaultValue memory pointer of that property
	 * @return the overridden property operation */
	COREUOBJECT_API static EOverriddenPropertyOperation GetOverriddenPropertyOperation(const FArchive& Ar, FProperty* Property = nullptr, uint8* DataPtr = nullptr, const uint8* DefaultValue = nullptr);

	/**
	 * Use the port text path to retrieve the current overridden property operation to know if it has to be serialized or not
	 * @param DataPtr to the memory of that property
	 * @param DefaultValue memory pointer of that property
	 * @param PortFlags for the import/export text operation
	 * @return the overridden property operation */
	COREUOBJECT_API static EOverriddenPropertyOperation GetOverriddenPropertyOperationForPortText(const void* DataPtr, const void* DefaultValue, int32 PortFlags);

	/**
	 * Retrieve the current overridden property operation to know if it has to be serialized or not from a FArchiveSerializedPropertyChain
	 * @param PortFlags for the import/export text operation
	 * @param CurrentPropertyChain the current chain of property leading to the property if any
	 * @param Property the property about to be serialized, can be null
	 * @param DataPtr to the memory of that property
	 * @param DefaultValue memory pointer of that property
	 * @return the overridden property operation */
	COREUOBJECT_API static EOverriddenPropertyOperation GetOverriddenPropertyOperation(const int32 PortFlags, const FArchiveSerializedPropertyChain* CurrentPropertyChain, FProperty* Property, const void* DataPtr, const void* DefaultValue);

	/** Retrieve the current overridden property operation set by the overridable serialization scopes (FEnableOverridablePropertyScope, FOverridablePropertyPathScope).  */
	COREUOBJECT_API static EOverriddenPropertyOperation GetCurrentOverriddenPropertyOperation(TNotNull<UObject*> Owner, bool* bOutInherited = nullptr, const FOverriddenPropertyNode** OutEndNode = nullptr);
	
	/**
	 * Call during the import text
	 * @return the current text import property path */
	COREUOBJECT_API static FPropertyVisitorPath* GetOverriddenPortTextPropertyPath();

	/**
	 * Call during the import text to set the property path
	 * @param Path to start tracking the property path*/
	COREUOBJECT_API static void SetOverriddenPortTextPropertyPath(FPropertyVisitorPath& Path);

	/** Call during the import text to reset property path */
	COREUOBJECT_API static void ResetOverriddenPortTextPropertyPath();

	/** To know if the specified property should shadow serialize its values for OS */
	COREUOBJECT_API static bool ShouldPropertyShadowSerializeSubObject(TNotNull<const FProperty*> Property);
	
	/** Method to determine whether the object should use its own instancing object graph e.g. during import.
	* When importing hierarchies of objects with instanced sub-objects we don't want to use the
	* instancing graph of our outer objects since we need our dedicated instances.
	* For example:
	*
	*	A_CDO { SubObj }
	*	PastedObj { A_1{ SubObj_1 } A_2{ SubObj_1 } }
	*
	*	by sharing the instancing graph, we end up with both SubObj_1 being the same pointer
	*	by using a dedicated instancing graph, both SubObj_1 are newly created object pointer 
	* 
	* @param Object The object that should be tested.
	* @param UsesOverrides Whether the given object has or will have overrides enabled. If unset, this will be determined from the object itself.
	* @returns True if this object should use its own instancing object graph e.g. during import. Otherwise, false.
	*/
	COREUOBJECT_API static bool ShouldUseDedicatedInstancingGraph(TNotNull<const UObject*> Object, TOptional<bool> UsesOverrides = {});
	/** Method to determine whether the object should use its own instancing object graph e.g. during import.
	 * @param Class The class that will be used to create the new object.
	 * @param Flags The flags that will be used to create the new object.
	 * @param Template The template that will be used to create the new object.
	 * @param bUsesOverrides Whether the given object has or will have overrides enabled.
	 * @see The other ShouldUseDedicatedInstancingGraph overload provides more information.
	 * @returns True if a dedicated instancing object graph should be used when creating and loading the object. Otherwise, false.
	 */
	COREUOBJECT_API static bool ShouldUseDedicatedInstancingGraphForNewObject(TNotNull<const UClass*> Class, EObjectFlags Flags,
		const UObject* Template, bool bUsesOverrides);

private:

	friend struct FOverridableSerializationLogicInternalAdapter;
	
	static ECapabilities Capabilities;
	static thread_local bool bUseOverridableSerialization;
	static thread_local FOverriddenPropertySet* OverriddenProperties;
	static thread_local FPropertyVisitorPath* OverriddenPortTextPropertyPath;
};

/*
 *************************************************************************************
 * Overridable serialization is experimental, not supported and use at your own risk *
 *************************************************************************************
 * Scope responsible for enabling/disabling the overridable serialization from the parameters
*/
struct FEnableOverridableSerializationScope
{
	COREUOBJECT_API FEnableOverridableSerializationScope(bool bEnableOverridableSerialization, FOverriddenPropertySet* OverriddenProperties);
	COREUOBJECT_API ~FEnableOverridableSerializationScope();

protected:
	bool bOverridableSerializationEnabled = false;
	bool bWasOverridableSerializationEnabled = false;
	FOverriddenPropertySet* SavedOverriddenProperties = nullptr;
};


/*
 *************************************************************************************
 * Overridable serialization is experimental, not supported and use at your own risk *
 *************************************************************************************
 * Scope responsible for tracking current property path for overridden property operations or text importing
*/
struct FOverridablePropertyPathScope
{
	COREUOBJECT_API FOverridablePropertyPathScope(const FProperty* InProperty, int32 InIndex = INDEX_NONE, EPropertyVisitorInfoType InPropertyInfo = EPropertyVisitorInfoType::None);
	COREUOBJECT_API ~FOverridablePropertyPathScope();

protected:

	const FProperty* Property = nullptr;
	FPropertyVisitorPath DefaultPath;
};

/*
 *************************************************************************************
 * Overridable serialization is experimental, not supported and use at your own risk *
 *************************************************************************************
 * Scope responsible for enabling/disabling overridden property operations from the parameters
*/
struct FEnableOverridablePropertyScope
{
	COREUOBJECT_API FEnableOverridablePropertyScope(bool bEnableOverridableSerialization, FOverriddenPropertySet* OverriddenProperties);
	COREUOBJECT_API ~FEnableOverridablePropertyScope();

protected:
	FEnableOverridableSerializationScope EnableOverridableSerializationScope;
	FPropertyVisitorPath* SavedPath = nullptr;
};

/*
 * Override operation type for each property node
 */
UENUM()
enum class EOverriddenPropertyOperation : uint8
{
	None =	0,	/* no overridden operation was recorded on this property  */
	Modified,	/* some sub property has recorded overridden operation */
	Replace,	/* everything has been overridden from this property down to every sub property/sub object*/
	Add,		/* this element was added in the container */
	Remove,		/* this element was removed from the container */
	SubObjectsShadowing, /* only used to serialize/collect the subobjects, this saved data can be skipped at loading unless loading a loose property or in a placeholder which will keep reference to subobjects */
	Externalized, /* this indicates the elements are stored externally */
};

inline TOptional<EOverriddenPropertyOperation> GetOverriddenOperationFromString(const FString& OverriddenOperationString)
{
	int64 EnumValue = StaticEnum<EOverriddenPropertyOperation>()->GetValueByNameString(StaticEnum<EOverriddenPropertyOperation>()->GetName() + FString("::") + OverriddenOperationString);
	if (EnumValue == INDEX_NONE)
	{
		return TOptional<EOverriddenPropertyOperation>();
	}

	return TOptional((EOverriddenPropertyOperation)EnumValue);
}

inline TOptional<EOverriddenPropertyOperation> GetOverriddenOperationFromName(const FName OverriddenOperationName)
{
	return GetOverriddenOperationFromString(OverriddenOperationName.ToString());
}

inline FString GetOverriddenOperationString(EOverriddenPropertyOperation Operation)
{
	return UEnum::GetValueAsString(Operation).RightChop(StaticEnum<EOverriddenPropertyOperation>()->GetName().Len() + /*::*/2);
}

namespace UE::OverriddenProperties
{
	// Backs OverridableSerialization.PathEqualityMode; see FOverriddenPropertyPath::operator==.
	// 0 = hash only, 1 = hash + Path compare, 2 = hash only + checkf on collision (default).
	// Declared here because operator== is inline and hot.
	COREUOBJECT_API extern int32 GPathEqualityMode;
}

USTRUCT()
struct FOverriddenPropertyPath
{
	GENERATED_BODY()

	FOverriddenPropertyPath(const FName Name);

	FOverriddenPropertyPath() = default;
	FOverriddenPropertyPath(const FOverriddenPropertyPath&) = default;
	FOverriddenPropertyPath(FOverriddenPropertyPath&&) = default;
	FOverriddenPropertyPath& operator=(const FOverriddenPropertyPath&) = default;
	FOverriddenPropertyPath& operator=(FOverriddenPropertyPath&&) = default;

	FOverriddenPropertyPath& operator=(const FName Name);
	FOverriddenPropertyPath operator+(const FName Name) const;
	FOverriddenPropertyPath operator+(const FOverriddenPropertyPath& Other) const;
	void operator+=(const FName Name);
	void operator+=(const TArray<FName>& Names);
	void operator+=(const FOverriddenPropertyPath& Other)
	{
		this->operator+=(Other.Path);
	}

	bool operator==(const FOverriddenPropertyPath& Other) const
	{
		// CachedHash is a DIGEST of Path, so treating it as identity means a hash collision aliases two
		// genuinely different paths onto one another. The aliased node was handed
		// back by FOverriddenPropertyNode::FindOrAddNode, the incoming array element never got a node of
		// its own, and it was saved as Shadowed rather than Added -- an entity or component silently
		// missing from the cooked package along with its whole child subtree.
		//
		// Widening to a 64-bit CityHash64 fold makes that astronomically unlikely rather than merely
		// unlikely, but "unlikely" is still a silent, unusable cook when it happens. The mode below is
		// deliberately not a boolean: it lets us run hash-only for speed while PROVING, loudly, that no
		// collision is occurring in practice -- and flip to the always-correct comparison the instant one
		// does. See OverridableSerialization.PathEqualityMode.
		if (CachedHash != Other.CachedHash)
		{
			return false;   // fast reject -- identical in every mode, and the overwhelmingly common case
		}

		switch (UE::OverriddenProperties::GPathEqualityMode)
		{
		case 0:
			// Hash only. Fastest, and what this code did before; a collision aliases silently.
			return true;

		case 1:
			// Hash as fast reject, Path confirms. Always correct.
			return Path == Other.Path;

		default:
			// Hash only, but assert the paths really do match. Correct AND loud: a collision fails the
			// cook where we can see it, instead of corrupting the package. checkf compiles out where
			// DO_CHECK is 0, so this degrades to mode 0 in Shipping -- which is the intended fast path.
			checkf(Path == Other.Path,
				TEXT("FOverriddenPropertyPath hash collision: two different paths share CachedHash 0x%016llX ")
				TEXT("('%s' vs '%s'). This aliases their override nodes and drops content from the cook ")
				TEXT("Set OverridableSerialization.PathEqualityMode=1 to compare paths."),
				CachedHash, *ToString(), *Other.ToString());
			return true;
		}
	}

	bool IsEmpty() const
	{
		return Path.IsEmpty();
	}

	void Empty(int32 Slack)
	{
		Path.Empty(Slack);
		CachedHash = 0;
	}

	const TArray<FName>& GetNames() const { return Path; }
	
	COREUOBJECT_API FString ToString() const;

private:
	UPROPERTY()
	TArray<FName> Path;

	// 64-bit CityHash64 fold of each name's in-process FName identity (comparison index + number).
	// Not stable across processes and never needs to be -- overridden property data is reconstructed on
	// load. Widening this changes the serialized property type, which is harmless for the same reason:
	// any value read from older data is recomputed before it is used.
	UPROPERTY()
	uint64 CachedHash = 0;

	friend uint32 GetTypeHash(const FOverriddenPropertyPath& MappableString)
	{
		// Hashed containers still want 32 bits; narrowing here only affects bucketing, never identity,
		// because operator== compares the full 64-bit CachedHash (and, per mode, the Path itself).
		return GetTypeHash(MappableString.CachedHash);
	}
};

// helper struct that allocates space to temporarily store/own the value of a property and free the memory when it destructs
struct FScopedPropertyValue
{
	explicit FScopedPropertyValue() = default;
	explicit FScopedPropertyValue(FProperty* Property);
	~FScopedPropertyValue();
	FScopedPropertyValue(FScopedPropertyValue&& Other);
	FScopedPropertyValue& operator=(FScopedPropertyValue&& Other);
	FScopedPropertyValue(const FScopedPropertyValue& Other) = delete;
	FScopedPropertyValue& operator=(const FScopedPropertyValue& Other) = delete;
	operator bool() const;
	void* GetData() const;

private:
	FProperty* Property = nullptr;
	void* Data = nullptr;
};

/** Type to identify the override of a specific property instance or container element. Prone to change, the internals are inaccessible on purpose. */
USTRUCT()
struct FOverriddenPropertyNodeID
{
	GENERATED_BODY()
private:
	/** Type to identify the override of a specific property instance or container element. Prone to change, the internals are inaccessible on purpose.
	 *  Note that the ID is constructed in an _uncompiled_ state, meaning it is mainly valid while on stack, but does not support long-term storage, hashing, serialization or reinstantiation.
	 *  It can be compiled into a valid long-term state with the "Compile" function. The overridable systems will do this automatically when an uncompiled id is passed to it.
	 */
	class FVariantImpl
	{
		/** Subtype to identify a specific property. Expensive to construct, so using FProperty directly (e.g. for equality) is preferable. */
		struct FPropertyID
		{
			FPropertyID() = default;
			FPropertyID(TNotNull<const FProperty*> InProperty)
				: Name(InProperty->GetFName())
				, TypeName(InProperty)
			{
			}
		
			bool UEOpEquals(const FPropertyID& Other) const
			{
				return Name == Other.Name && TypeName == Other.TypeName;
			}
			bool UEOpEquals(TNotNull<const FProperty*> Other) const
			{
				// The typename is expensive to construct, but we can circumvent this by comparing directly to the FProperty.
				return Name == Other->GetFName() && Other->CanSerializeFromTypeName(TypeName);
			}

			bool Serialize(FArchive& Ar)
			{
				Ar << Name << TypeName;
				return true;
			}
			friend FArchive& operator<<(FArchive& Ar, FPropertyID& P)
			{
				P.Serialize(Ar);
				return Ar;
			}
			
			friend uint32 GetTypeHash(const FPropertyID& P)
			{
				return HashCombineFast(GetTypeHash(P.Name), GetTypeHash(P.TypeName));
			}

			/** The name of the represented property. If a property is renamed, we don't want the override to apply anymore. */
			FName Name;
			
			/** The type of the represented property. If a property changes types, we don't want the override to apply anymore. */
			UE::FPropertyTypeName TypeName;
		};

		/** Subtype to identify a specific UObject. After reinstantiation newly constructed IDs may have a different hash. */
		struct FObjectID
		{
			FObjectID() = default;
			UE_API FObjectID(TNotNull<const UObject*> InObject);

			UE_API bool UEOpEquals(const FObjectID& Other) const;
			bool UEOpEquals(TNotNull<const UObject*> Other) const
			{
				return Object == Other;
			}

			bool Serialize(FArchive& Ar)
			{
				Ar << Object << ObjectIndex << SerialNumber;
				return true;
			}
			friend FArchive& operator<<(FArchive& Ar, FObjectID& P)
			{
				P.Serialize(Ar);
				return Ar;
			}
			
			friend uint32 GetTypeHash(const FObjectID& P)
			{
				return HashCombineFast(GetTypeHash(P.ObjectIndex), GetTypeHash(P.SerialNumber));
			}
						
			void HandleObjectsReInstantiated(const TMap<UObject*, UObject*>& Map);
			void HandleDeadObjectReferences(const TSet<UObject*>& ActiveInstances, const TSet<UObject*>& TemplateInstances);
			
			TWeakObjectPtr<const UObject> Object;

			// Store the UObject's object index and serial number separately. This has several reasons:
			// 1. IDOs may want to identify their instance counterpart.
			// 2. TWeakObjectPtr changes upon reinstantiation. This would change the hash.
			// 3. TWeakObjectPtr changes upon garbage collection. This would change equality, as two gc'd objects are equal.
			int32 ObjectIndex = 0;
			int32 SerialNumber = 0;
		};

		/** Uncompiled counterpart to FPropertyID. Stores a raw FProperty pointer. */
		struct FPropertyIDUncompiled
		{
			const FProperty* Property;

			bool UEOpEquals(const FPropertyIDUncompiled& Other) const
			{
				return Property == Other.Property;
			}

			bool UEOpEquals(TNotNull<const FProperty*> Other) const
			{
				return Property == Other;
			}

			friend FArchive& operator<<(FArchive& Ar, FPropertyIDUncompiled&)
			{
				checkf(false, TEXT("Override ID must be compiled to support serialization!"));
				return Ar;
			}

			friend uint32 GetTypeHash(const FPropertyIDUncompiled&)
			{
				checkf(false, TEXT("Override ID must be compiled to support hashing!"));
				return 0;
			}
		};

		/** Uncompiled counterpart to FObjectID. Stores a raw UObject pointer. */
		struct FObjectIDUncompiled
		{
			const UObject* Object;

			bool UEOpEquals(const FObjectIDUncompiled& Other) const
			{
				return Object == Other.Object;
			}

			bool UEOpEquals(TNotNull<const UObject*> Other) const
			{
				return Object == Other;
			}

			friend FArchive& operator<<(FArchive& Ar, FObjectIDUncompiled&)
			{
				checkf(false, TEXT("Override ID must be compiled to support serialization!"));
				return Ar;
			}

			friend uint32 GetTypeHash(const FObjectIDUncompiled&)
			{
				checkf(false, TEXT("Override ID must be compiled to support hashing!"));
				return 0;
			}
		};
		
	public:
		FVariantImpl() = default;
		FVariantImpl(TNotNull<const FProperty*> FromProperty)
			: Value(TInPlaceType<FPropertyIDUncompiled>(), FromProperty)
		{
		}
		FVariantImpl(TNotNull<const UObject*> FromObject)
			: Value(TInPlaceType<FObjectIDUncompiled>(), FromObject)
		{
		}

		/** Returns a compiled ID in a valid state for long-term storage, hashing, serialization, reinstantiation etc. */
		template<typename InputType>
		[[nodiscard]] static FVariantImpl Compile(InputType&& Input)
		{
			// Build the compiled value outside the destination, to prevent multi-threading (e.g. Reinstantiation) to access it before it is ready.
			FVariantImpl Result(Forward<InputType>(Input));
			if (const FPropertyIDUncompiled* Uncompiled = Result.Value.TryGet<FPropertyIDUncompiled>())
			{
				return FVariantImpl(TInPlaceType<FPropertyID>(), Uncompiled->Property);
			}
			if (const FObjectIDUncompiled* Uncompiled = Result.Value.TryGet<FObjectIDUncompiled>())
			{
				return FVariantImpl(TInPlaceType<FObjectID>(), Uncompiled->Object);
			}
			return Result;
		}

		/** Whether the ID is in a valid state for is long-term storage, hashing, serialization, reinstantiation etc.  */
		bool IsCompiled() const
		{
			return !Value.IsType<FPropertyIDUncompiled>() && !Value.IsType<FObjectIDUncompiled>();
		}

		UE_API bool UEOpEquals(const FVariantImpl& Other) const;
		bool UEOpEquals(TNotNull<const FProperty*> Other) const { return IsEqual<FPropertyID>(Other) || IsEqual<FPropertyIDUncompiled>(Other); }
		bool UEOpEquals(TNotNull<const UObject*> Other) const { return IsEqual<FObjectID>(Other) || IsEqual<FObjectIDUncompiled>(Other); }

		friend uint32 GetTypeHash(const FVariantImpl& P)
		{
			return GetTypeHash(P.Value);
		}

		bool Serialize(FArchive& Ar)
		{
			Ar << Value;
			return true;
		}	
		friend FArchive& operator<<(FArchive& Ar, FVariantImpl& P)
		{
			P.Serialize(Ar);
			return Ar;
		}
		
		void HandleObjectsReInstantiated(const TMap<UObject*, UObject*>& Map);
		void HandleDeadObjectReferences(const TSet<UObject*>& ActiveInstances, const TSet<UObject*>& TemplateInstances);
		
	private:
		FVariantImpl(FName FromName)
			: Value(TInPlaceType<FName>(), FromName)
		{
		}
		FVariantImpl(FString FromString)
			: Value(TInPlaceType<FString>(), MoveTemp(FromString))
		{
		}

		template<typename U, typename... ArgTypes
			UE_REQUIRES(std::is_constructible_v<U, ArgTypes...>)
		>
		explicit FVariantImpl(TInPlaceType<U>&&, ArgTypes&&... Args)
			: Value(TInPlaceType<U>(), Forward<ArgTypes>(Args)...)
		{
		}
		
		template<typename StoredType, typename OtherType>
		bool IsEqual(const OtherType& Other) const
		{
			static_assert(!std::is_same_v<StoredType, FEmptyVariantState>);
			const StoredType* StoredValue = Value.TryGet<StoredType>();
			return StoredValue && *StoredValue == Other;
		}
		
		TVariant<FEmptyVariantState, FName, FString, FPropertyID, FObjectID, FPropertyIDUncompiled, FObjectIDUncompiled> Value;
		
		friend struct FOverriddenPropertyNodeID;
	};
	
public:
	COREUOBJECT_API FOverriddenPropertyNodeID(TNotNull<const FProperty*> Property);
	COREUOBJECT_API FOverriddenPropertyNodeID(TNotNull<const UObject*> InObject);

	FOverriddenPropertyNodeID() = default;
	FOverriddenPropertyNodeID(const FOverriddenPropertyNodeID&) = default;
	FOverriddenPropertyNodeID(FOverriddenPropertyNodeID&&) = default;
	FOverriddenPropertyNodeID& operator=(const FOverriddenPropertyNodeID&) = default;
	FOverriddenPropertyNodeID& operator=(FOverriddenPropertyNodeID&&) = default;

	static COREUOBJECT_API FOverriddenPropertyNodeID RootNodeId();
	
	// Overridden property node array helpers
	static COREUOBJECT_API FOverriddenPropertyNodeID FromArrayElement(TNotNull<const FObjectPropertyBase*> ElementProperty, const void* ElementData);
	
	// Overridden property node map helpers
	static COREUOBJECT_API FOverriddenPropertyNodeID FromMapKey(const FProperty* KeyProperty, const void* KeyData);
	COREUOBJECT_API int32 ToMapInternalIndex(FScriptMapHelper& MapHelper) const;
	COREUOBJECT_API FScopedPropertyValue ToMapKey(FScriptMapHelper& MapHelper) const;

	COREUOBJECT_API bool operator==(const FOverriddenPropertyNodeID& Other) const;

	FString ToDebugString() const
	{
		return Path.ToString() + FString::Printf(TEXT(" (%s 0x%p)"), Object.IsValid() ? *Object->GetName() : TEXT("NULL"), Object.Get());
	}

	bool IsValid() const
	{
		return !Path.IsEmpty();
	}

	void HandleObjectsReInstantiated(const TMap<UObject*, UObject*>& Map);
	void HandleDeadObjectReferences(const TSet<UObject*>& ActiveInstances, const TSet<UObject*>& TemplateInstances);

	friend uint32 GetTypeHash(const FOverriddenPropertyNodeID& NodeID)
	{
		return GetTypeHash(NodeID.Path);
	}

	COREUOBJECT_API bool Serialize(FArchive& Ar);
	friend FArchive& operator<<(FArchive& Ar, FOverriddenPropertyNodeID& P)
	{
		P.Serialize(Ar);
		return Ar;
	}

private:
	FOverriddenPropertyNodeID(FName Name);
	FOverriddenPropertyNodeID(FString String);
	FString GetMapKey() const;

	FOverriddenPropertyNodeID(FOverriddenPropertyPath InPath, TWeakObjectPtr<const UObject> InObject, FVariantImpl InNewImpl)
		: Path(MoveTemp(InPath)), Object(MoveTemp(InObject)), NewImpl(MoveTemp(InNewImpl))
	{
	}

	/** DO NOT EXPOSE. To-be-deprecated. Internals should not be accessible by outside systems! */
	FName GetPropertyName() const { return Path.IsEmpty() ? FName() : Path.GetNames()[0]; }
	/** DO NOT EXPOSE. To-be-deprecated. Internals should not be accessible by outside systems! */
	const UObject* GetObject() const { return Object.Get(); }

	UPROPERTY()
	FOverriddenPropertyPath Path;

	UPROPERTY()
	TWeakObjectPtr<const UObject> Object;
	
	FVariantImpl NewImpl;

	friend struct FOverriddenPropertyNode;
	friend struct FArrayPropertyOverrideIDAccessor;
};

template<>
struct TStructOpsTypeTraits<FOverriddenPropertyNodeID> : public TStructOpsTypeTraitsBase2<FOverriddenPropertyNodeID>
{
	enum 
	{
		WithSerializer = true,
	};
	static constexpr EPropertyObjectReferenceType WithSerializerObjectReferences = EPropertyObjectReferenceType::None;
};

/*
 *************************************************************************************
 * Overridable serialization is experimental, not supported and use at your own risk *
 *************************************************************************************
 * Overridden property information node, there will be one per overriden property/subojects
 *
 */
USTRUCT()
struct FOverriddenPropertyNode
{
	GENERATED_BODY()

	FOverriddenPropertyNode() = default;
	FOverriddenPropertyNode(const FOverriddenPropertyNode&) = default;
	FOverriddenPropertyNode(FOverriddenPropertyNode&&) = default;
	FOverriddenPropertyNode& operator=(const FOverriddenPropertyNode&) = default;
	FOverriddenPropertyNode& operator=(FOverriddenPropertyNode&&) = default;

	explicit FOverriddenPropertyNode(const FOverriddenPropertyNodeID& InNodeID)
		: NodeID(InNodeID.Path, InNodeID.Object, FOverriddenPropertyNodeID::FVariantImpl::Compile(InNodeID.NewImpl))
	{
	}
	explicit FOverriddenPropertyNode(FOverriddenPropertyNodeID&& InNodeID)
		: NodeID(MoveTemp(InNodeID.Path), MoveTemp(InNodeID.Object), FOverriddenPropertyNodeID::FVariantImpl::Compile(MoveTemp(InNodeID.NewImpl)))
	{
	}

private:
	UPROPERTY()
	FOverriddenPropertyNodeID NodeID;

	UPROPERTY()
	EOverriddenPropertyOperation Operation = EOverriddenPropertyOperation::None;

	// Unable to make this a UPROPERTY() because of this UHT error:
	// 'Struct' recursion via arrays is unsupported for properties.
	// Instead will be serializing by hand
	TArray<FOverriddenPropertyNode> SubPropertyNodes;

public:

	const FOverriddenPropertyNodeID& GetNodeID() const
	{
		return NodeID;
	}

	EOverriddenPropertyOperation GetOperation() const
	{
		return Operation;
	}

	UE_API void SetOperation(EOverriddenPropertyOperation InOperation);

	TArray<FOverriddenPropertyNode>& GetSubPropertyNodes()
	{
		return SubPropertyNodes;
	}

	const TArray<FOverriddenPropertyNode>& GetSubPropertyNodes() const
	{
		return SubPropertyNodes;
	}

	FOverriddenPropertyNode* FindNode(const FOverriddenPropertyNodeID& InNodeID)
	{
		return const_cast<FOverriddenPropertyNode*>(static_cast<const FOverriddenPropertyNode*>(this)->FindNode(InNodeID));
	}
	
	const FOverriddenPropertyNode* FindNode(const FOverriddenPropertyNodeID& InNodeID) const
	{
		return SubPropertyNodes.FindByKey(InNodeID);
	}
	
	UE_API FOverriddenPropertyNode& FindOrAddNode(const FOverriddenPropertyNodeID& NodeID);

	UE_API bool RemoveSubPropertyNode(const FOverriddenPropertyNodeID& NodeID);

	bool operator==(const FOverriddenPropertyNode& Other) const
	{
		return NodeID == Other.NodeID;
	}

	bool operator==(const FOverriddenPropertyNodeID& Other) const
	{
		return NodeID == Other;
	}
	
	UE_API void Reset();

	void HandleObjectsReInstantiated(const TMap<UObject*, UObject*>& Map);
	void HandleDeadObjectReferences(const TSet<UObject*>& ActiveInstances, const TSet<UObject*>& TemplateInstances);

	UE_API bool Serialize(FArchive& Ar);
	friend FArchive& operator<<(FArchive& Ar, FOverriddenPropertyNode& P)
	{
		P.Serialize(Ar);
		return Ar;
	}
};

template<>
struct TStructOpsTypeTraits<FOverriddenPropertyNode> : public TStructOpsTypeTraitsBase2<FOverriddenPropertyNode>
{
	enum 
	{
		WithSerializer = true,
	};
	static constexpr EPropertyObjectReferenceType WithSerializerObjectReferences = EPropertyObjectReferenceType::None;
};

/*
 * Property change notification type mapping the Pre/PostEditChange callbacks
 */
enum class EPropertyNotificationType : uint8
{
	PreEdit,
	PostEdit
};

/*
 *************************************************************************************
 * Overridable serialization is experimental, not supported and use at your own risk *
 *************************************************************************************
 * Structure holding and tracking overridden properties of an UObject
 */
USTRUCT()
struct FOverriddenPropertySet
{
	GENERATED_BODY()

public:

	FOverriddenPropertySet() = default;
	FOverriddenPropertySet(TNotNull<UObject*> InOwner)
		: Owner(InOwner)
	{}

	/**
	 * Retrieve the overridable operation from the specified the edit property chain node
	 * @param PropertyIterator leading to the property interested in, invalid iterator will return the operation of the object itself
	 * @param bOutInheritedOperation optional parameter to know if the state returned was inherited from a parent property
	 * @param OutEndNode optional parameter to receive the node of the last property in the path if not inherited. The node might still be a nullptr if the property has the 'AlwaysOverridden' flag.
	 * @return the current type of override operation on the property */
	UE_API EOverriddenPropertyOperation GetOverriddenPropertyOperation(FPropertyVisitorPath::Iterator PropertyIterator, bool* bOutInheritedOperation = nullptr, const FOverriddenPropertyNode** OutEndNode = nullptr) const;

	/**
	 * Clear any properties from the serialized property chain node
	 * @param PropertyIterator leading to the property to clear, invalid iterator will clear the overrides on the object itself
	 * @return if the operation was successful */
	UE_API bool ClearOverriddenProperty(FPropertyVisitorPath::Iterator PropertyIterator);

	/**
	 * Utility methods that call NotifyPropertyChange(Pre/PostEdit)
	 * @param PropertyIterator leading to the property that is changing, invalid iterator means it is the object itself that is changing
	 * @param Data memory of the current property */
	UE_API void OverrideProperty(FPropertyVisitorPath::Iterator PropertyIterator, const void* Data);

	/**
	 * Utility method that allows to indicate if an array property has its content externalized or not
	 * @param Property The property in the set that is being externalized/internalized 
	 * @param bExternal Indicate if the content will be stored externally */
	UE_API void SetExternalizedOverriddenProperty(const FOverriddenPropertyNodeID& NodeID, bool bExternal);

	/**
	 * Handling and storing modification on a property of an object
	 * @param Notification type either pre/post property overridden
	 * @param PropertyIterator leading to the property that is changing, null means it is the object itself that is changing
	 * @param ChangeType of the current operation
	 * @param Data memory of the current property */
	UE_API void NotifyPropertyChange(const EPropertyNotificationType Notification, FPropertyVisitorPath::Iterator PropertyIterator, const EPropertyChangeType::Type ChangeType, const void* Data);

	/**
	 * Retrieve the overridable operation from the specified the serialized property chain and the specified property
	 * @param CurrentPropertyChain leading to the property being serialized if any, null or empty it will return the node of the object itself
	 * @param Property being serialized if any, if null it will fallback on the last property of the chain
	 * @return the current type of override operation on the property */
	UE_API EOverriddenPropertyOperation GetOverriddenPropertyOperation(const FArchiveSerializedPropertyChain* CurrentPropertyChain, FProperty* Property) const;

	/**
	 * Restores the overridable operation of the current property from the serialized property chain and the specified property
	 * @param Operation to set for this property
	 * @param CurrentPropertyChain leading to the property being serialized if any, null or empty it will return the node of the object itself
	 * @param Property being serialized if any, if null it will fallback on the last property of the chain
	 * @return the node containing the information of the overridden property */
	UE_API FOverriddenPropertyNode* RestoreOverriddenPropertyOperation(EOverriddenPropertyOperation Operation, const FArchiveSerializedPropertyChain* CurrentPropertyChain, FProperty* Property);

	/**
	 * Conditionally restores the overridable operation of the current property from the serialized property chain and the specified property
	 * @note: This will not restore modified state, has restoring sub properties will do it anyway. 
	 * @param Operation to set for this property
	 * @param CurrentPropertyChain leading to the property being serialized if any, null or empty it will return the node of the object itself
	 * @param Property being serialized if any, if null it will fallback on the last property of the chain
	 * @return the node containing the information of the overridden property */
	UE_API FOverriddenPropertyNode* ConditionallyRestoreOverriddenPropertyOperation(EOverriddenPropertyOperation Operation, const FArchiveSerializedPropertyChain* CurrentPropertyChain, FProperty* Property);

	/**
	 * Retrieve the overridden property node from the serialized property chain
	 * @param CurrentPropertyChain leading to the property being serialized if any, null or empty it will return the node of the object itself
	 * @return the node containing the information of the overridden property */
	UE_API const FOverriddenPropertyNode* GetOverriddenPropertyNode(const FArchiveSerializedPropertyChain* CurrentPropertyChain) const;
	UE_API const FOverriddenPropertyNode* GetOverriddenPropertyNode(const FOverriddenPropertyNodeID& NodeID) const;

	/**
	 * Retrieve the root overridden property node (read-only variant).
	 * @return the root node of the property set */
	const FOverriddenPropertyNode& GetRootOverriddenPropertyNode() const 
	{ 
		return RootNode; 
	}

	/**
	 * Retrieve the root overridden property node (mutable variant).
	 * @return the root node of the property set */
	FOverriddenPropertyNode& GetRootOverriddenPropertyNode() 
	{ 
		return RootNode; 
	}

	/**
	 * Retrieve the overridable operation given the property key
	 * @param NodeID that uniquely identify the property within the object 
	 * @return the current type of override operation on the property */
	UE_API EOverriddenPropertyOperation GetSubPropertyOperation(const FOverriddenPropertyNodeID& NodeID) const;

	/**
	 * Restores the overridable operation of a sub property of the specified node.
	 * @param Operation to set for this property
	 * @param Node from where the sub property is owned by
	 * @param NodeID the ID of the sub property 
	 * @return the node to the sub property */
	UE_API FOverriddenPropertyNode* RestoreSubPropertyOperation(EOverriddenPropertyOperation Operation, FOverriddenPropertyNode& Node, const FOverriddenPropertyNodeID& NodeID);

	/**
	 * Restores the overridable operation of a sub object of the specified node.
	 * @param Operation to set for this property
	 * @param Node from where the sub property is owned by
	 * @param SubObject of the operation
	 * @return the node to the sub property */
	UE_API FOverriddenPropertyNode* RestoreSubObjectOperation(EOverriddenPropertyOperation Operation, FOverriddenPropertyNode& Node, TNotNull<UObject*> SubObject);
	/**
	 * Check if this is an overridden property set of a CDO and that this property is owned by the class of this CDO
	 * NOTE: this is used to know if a property should be serialized to keep its default CDO value.
	 * @param Property 
	 * @return 
	 */
	UE_API bool IsCDOOwningProperty(const FProperty& Property) const;

	/**
	 * Resets all overrides of the object */
	UE_API void Reset(bool bShouldDirtyObject = true);
	UE_API void HandleObjectsReInstantiated(const TMap<UObject*, UObject*>& Map);
	UE_API void HandleDeadObjectReferences(const TSet<UObject*>& ActiveInstances, const TSet<UObject*>& TemplateInstances);

	/* return whether this object is considered added or not */
	bool WasAdded() const
	{
		return bWasAdded;
	}

	void SetWasAdded(bool bInWasAdded)
	{
		bWasAdded = bInWasAdded;
	}

	TObjectPtr<UObject> GetOwner() const
	{
		return Owner;
	}

	/**
	 * Restore some of the overridden state that is not necessarily restored by the CPFUO
	 * (ex: bWasAdded come from the owner of the object and reinstantiating the object does not preserve it)
	 * @param FromOverriddenProperties overridable properties to restore from*/
	UE_API void RestoreOverriddenState(const FOverriddenPropertySet& FromOverriddenProperties);

	/**
	 * Converts the state of all nodes in the property set into a string (for debug purposes).
	 * @return a string representing all the nodes in the set */
	UE_API FString ToDebugString() const;

protected:

	UE_API EOverriddenPropertyOperation GetOverriddenPropertyOperation(const FOverriddenPropertyNode* ParentPropertyNode, FPropertyVisitorPath::Iterator PropertyIterator, bool* bOutInheritedOperation, const FOverriddenPropertyNode** OutEndNode, const void* Data) const;
	UE_API bool ClearOverriddenProperty(FOverriddenPropertyNode& ParentPropertyNode, FPropertyVisitorPath::Iterator PropertyIterator, const void* Data);
	UE_API void NotifyPropertyChange(FOverriddenPropertyNode* ParentPropertyNode, const EPropertyNotificationType Notification, FPropertyVisitorPath::Iterator PropertyIterator, const EPropertyChangeType::Type ChangeType, const void* Data, bool& bNeedsCleanup);
	UE_API void NotifyAllPropertyChange(FOverriddenPropertyNode* ParentPropertyNode, const EPropertyNotificationType Notification, const EPropertyChangeType::Type ChangeType, TNotNull<const UStruct*> Struct, const void* Data);

	UE_API EOverriddenPropertyOperation GetOverriddenPropertyOperation(const FOverriddenPropertyNode* ParentPropertyNode, const FArchiveSerializedPropertyChain* CurrentPropertyChain, FProperty* Property) const;
	UE_API FOverriddenPropertyNode* RestoreOverriddenPropertyOperation(EOverriddenPropertyOperation Operation, FOverriddenPropertyNode& ParentPropertyNode, const FArchiveSerializedPropertyChain* CurrentPropertyChain, FProperty* Property);
	UE_API const FOverriddenPropertyNode* GetOverriddenPropertyNode(const FOverriddenPropertyNode& ParentPropertyNode, const FArchiveSerializedPropertyChain* CurrentPropertyChain) const;

	UE_API UObject* TryGetInstancedSubObjectValue(const FObjectPropertyBase* FromProperty, const void* ValuePtr) const;

private:
	UPROPERTY()
	TObjectPtr<UObject> Owner = nullptr;

	UPROPERTY()
	bool bWasAdded = false;

	UPROPERTY()
	FOverriddenPropertyNode RootNode { RootNodeID };

	static inline FOverriddenPropertyNodeID RootNodeID = FOverriddenPropertyNodeID::RootNodeId();

public:
	bool bNeedsSubobjectTemplateInstantiation = false;
};

#undef UE_API
