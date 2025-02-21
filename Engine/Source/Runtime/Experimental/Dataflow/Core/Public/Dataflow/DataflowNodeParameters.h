// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/ScopeExit.h"
#include "UObject/UnrealType.h"
#include "Templates/UniquePtr.h"
#include "GenericPlatform/GenericPlatformCriticalSection.h"
#include "Serialization/Archive.h"

class  UDataflow;
struct FDataflowNode;
struct FDataflowOutput;
struct FDataflowConnection;

#define DATAFLOW_EDITOR_EVALUATION WITH_EDITOR

namespace UE::Dataflow
{
	class FContext;

	typedef uint32 FContextCacheKey;

	/** Trait used to select the UObject* or TObjectPtr cache element path code. */
	template <typename T>
	struct TIsUObjectPtrElement
	{
		typedef typename TDecay<T>::Type Type;
		static constexpr bool Value = (std::is_pointer_v<Type> && std::is_convertible_v<Type, const UObjectBase*>) || TIsTObjectPtr_V<Type>;
	};

	struct FTimestamp
	{
		typedef uint64 Type;
		Type Value = Type(0);

		FTimestamp(Type InValue) : Value(InValue) {}
		bool operator>=(const FTimestamp& InTimestamp) const { return Value >= InTimestamp.Value; }
		bool operator<(const FTimestamp& InTimestamp) const { return Value < InTimestamp.Value; }
		bool operator==(const FTimestamp& InTimestamp) const { return Value == InTimestamp.Value; }
		bool IsInvalid() { return Value == Invalid; }
		bool IsInvalid() const { return Value == Invalid; }

		static DATAFLOWCORE_API Type Current();
		static DATAFLOWCORE_API Type Invalid; // 0
	};

	struct FRenderingParameter {
		FRenderingParameter() {}
		FRenderingParameter(FString InRenderName, FName InTypeName, const TArray<FName>& InOutputs)
			: Name(InRenderName), Type(InTypeName), Outputs(InOutputs) {}
		FRenderingParameter(FString InRenderName, FName InTypeName, TArray<FName>&& InOutputs)
			: Name(InRenderName), Type(InTypeName), Outputs(InOutputs) {}
		
		bool operator==(const FRenderingParameter& Other) const = default;

		FString Name = FString("");
		FName Type = FName("");
		TArray<FName> Outputs;
	};

	//--------------------------------------------------------------------
	// base class for all context cache entries 
	//--------------------------------------------------------------------
	struct FContextCacheElementBase 
	{
		enum EType
		{
			CacheElementTyped,
			CacheElementReference,
			CacheElementNull,
			CacheElementUObject, // UObjectPtr
			CacheElementUObjectArray // TArray of UObjectPtr
		};

		FContextCacheElementBase(EType CacheElementType, FGuid InNodeGuid = FGuid(), const FProperty* InProperty = nullptr, uint32 InNodeHash = 0, FTimestamp InTimestamp = FTimestamp::Invalid)
			: Type(CacheElementType)
			, NodeGuid(InNodeGuid)
			, Property(InProperty)
			, NodeHash(InNodeHash)
			, Timestamp(InTimestamp)
		{}
		virtual ~FContextCacheElementBase() {}

		// InReferenceDataKey is the key of the cache element this function is called on 
		virtual TUniquePtr<FContextCacheElementBase> CreateReference(FContextCacheKey InReferenceDataKey) const = 0;

		// clone the cache entry
		virtual TUniquePtr<FContextCacheElementBase> Clone(const FContext& Context) const = 0;

		template<typename T>
		inline const T& GetTypedData(const FContext& Context, const FProperty* PropertyIn, const T& Default) const;

		virtual const void* GetUntypedData(const FContext& Context, const FProperty* PropertyIn) const = 0;

		EType GetType() const {	return Type; }

		const FProperty* GetProperty() const { return Property; }
		const FTimestamp& GetTimestamp() const { return Timestamp; }
		void SetTimestamp(const FTimestamp& InTimestamp) { Timestamp = InTimestamp; }

		const FGuid& GetNodeGuid() const { return NodeGuid; }
		const uint32 GetNodeHash() const { return NodeHash; }

		// use this with caution: setting the property of a wrong type may cause problems
		void SetProperty(const FProperty* NewProperty) { Property = NewProperty; }

	private:
		friend struct FContextCache;

		EType Type;
		FGuid NodeGuid;
		const FProperty* Property = nullptr;
		uint32 NodeHash = 0;
		FTimestamp Timestamp = FTimestamp::Invalid;
	};

	//--------------------------------------------------------------------
	// Value storing context cache entry - strongly typed
	//--------------------------------------------------------------------
	template<class T>
	struct TContextCacheElement : public FContextCacheElementBase 
	{
		TContextCacheElement(FGuid InNodeGuid, const FProperty* InProperty, T&& InData, uint32 InNodeHash, FTimestamp Timestamp)
			: FContextCacheElementBase(EType::CacheElementTyped, InNodeGuid, InProperty, InNodeHash, Timestamp)
			, Data(Forward<T>(InData))
		{}

		TContextCacheElement(const TContextCacheElement<T>& Other)
			: FContextCacheElementBase(EType::CacheElementTyped, Other.GetNodeGuid(), Other.GetProperty(), Other.GetNodeHash(), Other.GetTimestamp())
			, Data(Other.Data)
		{}
		
		inline const T& GetData(const FContext& Context, const FProperty* PropertyIn, const T& Default) const;

		virtual const void* GetUntypedData(const FContext& Context, const FProperty* PropertyIn) const
		{
			return &Data;
		}

		const T& GetDataDirect() const { return Data; }

		inline virtual TUniquePtr<FContextCacheElementBase> CreateReference(FContextCacheKey InReferenceDataKey) const override;

		inline virtual TUniquePtr<FContextCacheElementBase> Clone(const FContext& Context) const override;

	private:
		typedef typename TDecay<T>::Type FDataType;  // Using universal references here means T could be either const& or an rvalue reference
		const FDataType Data;                        // Decaying T removes any reference and gets the correct underlying storage data type
	};

	//--------------------------------------------------------------------
	// Reference to another context cache entry 
	//--------------------------------------------------------------------
	template<class T>
	struct TContextCacheElementReference : public FContextCacheElementBase
	{
		TContextCacheElementReference(FGuid InNodeGuid, const FProperty* InProperty, FContextCacheKey InDataKey, uint32 InNodeHash, FTimestamp Timestamp)
			: FContextCacheElementBase(EType::CacheElementReference, InNodeGuid, InProperty, InNodeHash, Timestamp)
			, DataKey(InDataKey)
		{}

		inline const T& GetData(const FContext& Context, const FProperty* PropertyIn, const T& Default) const;

		inline virtual const void* GetUntypedData(const FContext& Context, const FProperty* PropertyIn) const;

		inline virtual TUniquePtr<FContextCacheElementBase> CreateReference(FContextCacheKey InReferenceDataKey) const override;

		inline virtual TUniquePtr<FContextCacheElementBase> Clone(const FContext& Context) const override;

	private:
		const FContextCacheKey DataKey; // this is a key to another cache element
	};

	//--------------------------------------------------------------------
	// Null entry, this will always return a default value 
	//--------------------------------------------------------------------
	struct FContextCacheElementNull : public FContextCacheElementBase
	{
		//
		// IMPORTANT: 
		// Timestamp must be set to (Timestamp.Value - 1) to make sure that this type of entry is always invalid
		//
		FContextCacheElementNull(FGuid InNodeGuid, const FProperty* InProperty, FContextCacheKey InDataKey, uint32 InNodeHash, FTimestamp Timestamp)
			: FContextCacheElementBase(EType::CacheElementNull, InNodeGuid, InProperty, InNodeHash, FTimestamp(Timestamp.Value - 1))
		{}

		virtual const void* GetUntypedData(const FContext& Context, const FProperty* PropertyIn) const
		{
			return nullptr;
		}

		inline virtual TUniquePtr<FContextCacheElementBase> CreateReference(FContextCacheKey InReferenceDataKey) const override;

		inline virtual TUniquePtr<FContextCacheElementBase> Clone(const FContext& Context) const override;
	};

	//--------------------------------------------------------------------
	// UObject cache element, prevents the object from being garbage collected while in the cache
	//--------------------------------------------------------------------
	template<class T>
	struct TContextCacheElementUObject : public FContextCacheElementBase, public FGCObject
	{
		TContextCacheElementUObject(FGuid InNodeGuid, const FProperty* InProperty, T&& InObjectPtr, uint32 InNodeHash, FTimestamp Timestamp)
			: FContextCacheElementBase(EType::CacheElementUObject, InNodeGuid, InProperty, InNodeHash, Timestamp)
			, ObjectPtr(InObjectPtr)
		{}

		TContextCacheElementUObject(const TContextCacheElementUObject<T>& Other)
			: FContextCacheElementBase(EType::CacheElementUObject, Other.GetNodeGuid(), Other.GetProperty(), Other.GetNodeHash(), Other.GetTimestamp())
			, ObjectPtr(Other.ObjectPtr)
		{}

		const T& GetData(const FContext& /*Context*/, const FProperty* /*PropertyIn*/, const T& /*Default*/) const
		{
			return ObjectPtr;
		}

		virtual const void* GetUntypedData(const FContext& /*Context*/, const FProperty* /*PropertyIn*/) const
		{
			return (void*)ObjectPtr;
		}

		inline virtual TUniquePtr<FContextCacheElementBase> CreateReference(FContextCacheKey InReferenceDataKey) const override;

		inline virtual TUniquePtr<FContextCacheElementBase> Clone(const FContext& Context) const override;

		//~ Begin FGCObject interface
		virtual void AddReferencedObjects(FReferenceCollector& Collector) override { Collector.AddReferencedObject(ObjectPtr); }
		virtual FString GetReferencerName() const override { return TEXT("TContextCacheElementUObject"); }
		//~ End FGCObject interface

	private:
		typedef typename TDecay<T>::Type FDataType;  // Using universal references here means T could be either const& or an rvalue reference
		FDataType ObjectPtr;                         // Decaying T removes any reference and gets the correct underlying storage data type
	};

	//--------------------------------------------------------------------
	// TArray<UObjectPtr> cache element, prevents the object from being garbage collected while in the cache
	//--------------------------------------------------------------------
	template<class T>
	struct TContextCacheElementUObjectArray : public FContextCacheElementBase, public FGCObject
	{
		template<typename ArrayT>
		TContextCacheElementUObjectArray(FGuid InNodeGuid, const FProperty* InProperty, ArrayT&& InObjectPtrArray, uint32 InNodeHash, FTimestamp Timestamp)
			: FContextCacheElementBase(EType::CacheElementUObjectArray, InNodeGuid, InProperty, InNodeHash, Timestamp)
			, ObjectPtrArray(Forward<ArrayT>(InObjectPtrArray))
		{}


		TContextCacheElementUObjectArray(const TContextCacheElementUObjectArray<T>& Other)
			: FContextCacheElementBase(EType::CacheElementUObject, Other.GetNodeGuid(), Other.GetProperty(), Other.GetNodeHash(), Other.GetTimestamp())
			, ObjectPtrArray(Other.ObjectPtrArray)
		{}

		const TArray<T>& GetData(const FContext& /*Context*/, const FProperty* /*PropertyIn*/, const TArray<T>& /*Default*/) const
		{
			return ObjectPtrArray;
		}

		virtual const void* GetUntypedData(const FContext& /*Context*/, const FProperty* /*PropertyIn*/) const
		{
			return (void*)&ObjectPtrArray;
		}

		inline virtual TUniquePtr<FContextCacheElementBase> CreateReference(FContextCacheKey InReferenceDataKey) const override;

		inline virtual TUniquePtr<FContextCacheElementBase> Clone(const FContext& Context) const override;

		//~ Begin FGCObject interface
		virtual void AddReferencedObjects(FReferenceCollector& Collector) override { Collector.AddReferencedObjects(ObjectPtrArray); }
		virtual FString GetReferencerName() const override { return TEXT("TContextCacheElementUObjectArray"); }
		//~ End FGCObject interface

	private:
		typedef typename TDecay<T>::Type FDataType;     // Using universal references here means T could be either const& or an rvalue reference
		TArray<FDataType> ObjectPtrArray;               // Decaying T removes any reference and gets the correct underlying storage data type
	};


	// cache element method implementation 
	template<class T>
	const T& FContextCacheElementBase::GetTypedData(const FContext& Context, const FProperty* PropertyIn, const T& Default) const
	{
		// check(PropertyIn->IsA<T>()); // @todo(dataflow) compile error for non-class T; find alternatives
		if (Type == EType::CacheElementTyped)
		{
			if constexpr (!TIsUObjectPtrElement<T>::Value)
			{
				return static_cast<const TContextCacheElement<T>&>(*this).GetData(Context, PropertyIn, Default);
			}
		}
		if (Type == EType::CacheElementReference)
		{
			return static_cast<const TContextCacheElementReference<T>&>(*this).GetData(Context, PropertyIn, Default);
		}
		if (Type == EType::CacheElementNull)
		{
			return Default; 
		}
		if (Type == EType::CacheElementUObjectArray)
		{
			if constexpr (TIsTArray<T>::Value)
			{
				if constexpr (TIsUObjectPtrElement<typename T::ElementType>::Value)
				{
					return static_cast<const TContextCacheElementUObjectArray<typename T::ElementType>&>(*this).GetData(Context, PropertyIn, Default);
				}
			}
		}
		if (Type == EType::CacheElementUObject)
		{
			if constexpr (TIsUObjectPtrElement<T>::Value)
			{
				return static_cast<const TContextCacheElementUObject<T>&>(*this).GetData(Context, PropertyIn, Default);
			}
		}
		check(false); // should never happen
		return Default;
	}

	struct FContextCache : public TMap<FContextCacheKey, TUniquePtr<FContextCacheElementBase>>
	{
		DATAFLOWCORE_API void Serialize(FArchive& Ar);
	};
};

inline FArchive& operator<<(FArchive& Ar, UE::Dataflow::FTimestamp& ValueIn)
{
	Ar << ValueIn.Value;
	Ar << ValueIn.Invalid;
	return Ar;
}

inline FArchive& operator<<(FArchive& Ar, UE::Dataflow::FContextCache& ValueIn)
{
	ValueIn.Serialize(Ar);
	return Ar;
}

namespace UE::Dataflow
{
	struct FContextPerfData
	{
		void Reset();
		void Accumulate(const FDataflowConnection* Connection, uint64 TotalTime, uint64 ExternalTime);

		struct FData
		{
			float InclusiveTimeMs = 0;
			float ExclusiveTimeMs = 0;
			UE::Dataflow::FTimestamp LastTimestamp = UE::Dataflow::FTimestamp(0); // timestamp of the owner node when data was last collected
		};
		TMap<FGuid, FData> DataPerOutput;
	};

	struct FContextCallstack
	{
		void Push(const FDataflowConnection* Connection);
		void Pop(const FDataflowConnection* Connection, uint64& OutTotalTime, uint64& OutExternalTime);
		const FDataflowConnection* Top() const;

		int32 Num() const;
		const FDataflowConnection* operator[](int32 Index);
		bool Contains(const FDataflowConnection* Connection) const;

		struct FEntry
		{
			const FDataflowConnection* Connection;
			uint64 StartTime = 0;
			uint64 ExternalTime = 0;

			bool operator==(const FDataflowConnection* OtherConnection) const
			{
				return (OtherConnection == Connection);
			}
		};
		TArray<FEntry> Callstack;
	};

	class FContext
	{
	protected:
		FContext(FContext&&) = default;
		FContext& operator=(FContext&&) = default;
		
		FContext(const FContext&) = delete;
		FContext& operator=(const FContext&) = delete;

		FContextCache DataStore;

	public:
		FContext() = default;
		virtual ~FContext() = default;

		static FName StaticType() { return FName("FContext"); }

		virtual bool IsA(FName InType) const { return InType==StaticType(); }

		virtual FName GetType() const { return FContext::StaticType(); }

		virtual int32 GetKeys(TSet<FContextCacheKey>& InKeys) const { return DataStore.GetKeys(InKeys); }

		template<class T>
		const T* AsType() const
		{
			if (IsA(T::StaticType()))
			{
				return static_cast<const T*>(this);
			}
			return nullptr;
		}

		template<class T>
		T* AsType()
		{
			if (IsA(T::StaticType()))
			{
				return static_cast<T*>(this);
			}
			return nullptr;
		}

		virtual void SetDataImpl(FContextCacheKey Key, TUniquePtr<FContextCacheElementBase>&& DataStoreEntry) = 0;
		
		template<typename T>
		void SetData(FContextCacheKey InKey, const FProperty* InProperty, T&& InValue, const FGuid& InNodeGuid, uint32 InNodeHash, const FTimestamp& InTimestamp)
		{
			TUniquePtr<FContextCacheElementBase> DataStoreEntry;
			bool bMadeEntry = false;
			if constexpr (TIsTArray<typename TDecay<T>::Type>::Value)
			{
				typedef typename TDecay<T>::Type ArrayType;
				if constexpr (TIsUObjectPtrElement<typename ArrayType::ElementType>::Value)
				{
					bMadeEntry = true;
					DataStoreEntry = MakeUnique<TContextCacheElementUObjectArray<typename ArrayType::ElementType>>(InNodeGuid, InProperty, Forward<T>(InValue), InNodeHash, InTimestamp);
				}
			}
			if (!bMadeEntry)
			{
				if constexpr (TIsUObjectPtrElement<T>::Value)
				{
					DataStoreEntry = MakeUnique<TContextCacheElementUObject<T>>(InNodeGuid, InProperty, Forward<T>(InValue), InNodeHash, InTimestamp);
				}
				else
				{
					DataStoreEntry = MakeUnique<TContextCacheElement<T>>(InNodeGuid, InProperty, Forward<T>(InValue), InNodeHash, InTimestamp);
				}
			}

			SetDataImpl(InKey, MoveTemp(DataStoreEntry));
		}

		void SetDataReference(FContextCacheKey Key, const FProperty* Property, FContextCacheKey ReferenceKey, const FTimestamp& InTimestamp)
		{
			// find the reference key to get 
			if (const TUniquePtr<FContextCacheElementBase>* CacheElement = GetDataImpl(ReferenceKey))
			{
				TUniquePtr<FContextCacheElementBase> CacheReferenceElement = (*CacheElement)->CreateReference(ReferenceKey);
				CacheReferenceElement->SetTimestamp(InTimestamp);

				SetDataImpl(Key, MoveTemp(CacheReferenceElement));
			}
			else
			{
				ensure(false); // could not find the original cache element 
			}
		}

		// this is useful when there's a need to have to have cache entry but  the type is not known and there no connected output
		// ( like reroute nodes with unconnected input for example ) 
		// in that case posting an invalid reference, will allow the evaluatino to go through and the node reading it will get a default value instead
		void SetNullData(FContextCacheKey InKey, const FProperty* InProperty, const FGuid& InNodeGuid, uint32 InNodeHash, const FTimestamp& InTimestamp)
		{
			TUniquePtr<FContextCacheElementNull> CacheNullElement = MakeUnique<FContextCacheElementNull>(InNodeGuid, InProperty, InKey, InNodeHash, InTimestamp);
			SetDataImpl(InKey, MoveTemp(CacheNullElement));
		}

		virtual const TUniquePtr<FContextCacheElementBase>* GetDataImpl(FContextCacheKey Key) const = 0;

		template<class T>
		const T& GetData(FContextCacheKey Key, const FProperty* InProperty, const T& Default = T()) const
		{
			if (const TUniquePtr<FContextCacheElementBase>* Cache = GetDataImpl(Key))
			{
				return (*Cache)->GetTypedData<T>(*this, InProperty, Default);
			}
			return Default;
		}

		const void* GetUntypedData(FContextCacheKey Key, const FProperty* InProperty) const
		{
			if (const TUniquePtr<FContextCacheElementBase>* Cache = GetDataImpl(Key))
			{
				return (*Cache)->GetUntypedData(*this, InProperty);
			}
			return nullptr;
		}

		virtual bool HasDataImpl(FContextCacheKey Key, FTimestamp InTimestamp = FTimestamp::Invalid) const = 0;
		
		bool HasData(FContextCacheKey Key, FTimestamp InTimestamp = FTimestamp::Invalid) const
		{
			FContextCacheKey IntKey = (FContextCacheKey)Key;
			return HasDataImpl(Key, InTimestamp);
		}

		virtual bool IsEmptyImpl() const = 0;

		bool IsEmpty() const
		{
			return IsEmptyImpl();
		}

		virtual void Serialize(FArchive& Ar)
		{
			FTimestamp Timestamp = FTimestamp::Invalid;
			Ar << Timestamp;
			Ar << DataStore;
		}

		DATAFLOWCORE_API FTimestamp GetTimestamp(FContextCacheKey Key) const;

		virtual void Evaluate(const FDataflowNode* Node, const FDataflowOutput* Output) = 0;
		virtual bool Evaluate(const FDataflowOutput& Connection) = 0;

		DATAFLOWCORE_API void PushToCallstack(const FDataflowConnection* Connection);
		DATAFLOWCORE_API void PopFromCallstack(const FDataflowConnection* Connection);
		DATAFLOWCORE_API bool IsInCallstack(const FDataflowConnection* Connection) const;

		DATAFLOWCORE_API FContextPerfData::FData GetPerfDataForNode(const FDataflowNode& Node) const;
		DATAFLOWCORE_API void ResetPerfDataForNode(const FDataflowNode& Node);

		DATAFLOWCORE_API bool IsCacheEntryAfterTimestamp(FContextCacheKey InKey, const FTimestamp InTimestamp) const;

		DATAFLOWCORE_API void Info(const FString& InInfo, const FDataflowNode* InNode = nullptr, const FDataflowOutput* InOutput = nullptr);
		DATAFLOWCORE_API int32 GetNumInfo() const;
		DATAFLOWCORE_API void Warning(const FString& InWarning, const FDataflowNode* InNode = nullptr, const FDataflowOutput* InOutput = nullptr);
		DATAFLOWCORE_API int32 GetNumWarnings() const;
		DATAFLOWCORE_API void Error(const FString& InError, const FDataflowNode* InNode = nullptr, const FDataflowOutput* InOutput = nullptr);
		DATAFLOWCORE_API int32 GetNumErrors() const;

		DATAFLOWCORE_API bool NodeHasWarning(const FDataflowNode* InNode) { return NodesWithWarning.Contains(InNode); };
		DATAFLOWCORE_API bool NodeHasError(const FDataflowNode* InNode) { return NodesWithError.Contains(InNode); };
		DATAFLOWCORE_API bool NodeFailed(const FDataflowNode* InNode) { return NodesFailed.Contains(InNode); };

		DATAFLOWCORE_API void ClearNodesData();
		DATAFLOWCORE_API void ClearNodeData(const FDataflowNode* InNode);

		DECLARE_MULTICAST_DELEGATE_TwoParams(FOnNodeBeginEvaluateMulticast, const FDataflowNode* Node, const FDataflowOutput* Output);
		FOnNodeBeginEvaluateMulticast OnNodeBeginEvaluateMulticast;

		DECLARE_MULTICAST_DELEGATE_TwoParams(FOnNodeFinishEvaluateMulticast, const FDataflowNode* Node, const FDataflowOutput* Output);
		FOnNodeFinishEvaluateMulticast OnNodeFinishEvaluateMulticast;

		DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnContextHasInfoMulticast, const FDataflowNode* Node, const FDataflowOutput* Output, const FString& Info);
		FOnContextHasInfoMulticast OnContextHasInfo;

		DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnContextHasWarningMulticast, const FDataflowNode* Node, const FDataflowOutput* Output, const FString& Info);
		FOnContextHasWarningMulticast OnContextHasWarning;

		DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnContextHasErrorMulticast, const FDataflowNode* Node, const FDataflowOutput* Output, const FString& Info);
		FOnContextHasErrorMulticast OnContextHasError;

	protected:
		DATAFLOWCORE_API void BeginContextEvaluation(const FDataflowNode* Node, const FDataflowOutput* Output);

	private:
#if DATAFLOW_EDITOR_EVALUATION
		FContextCallstack Callstack;
		FContextPerfData PerfData;
#endif
		TSet<const FDataflowNode*> NodesWithInfo;
		TSet<const FDataflowNode*> NodesWithWarning;
		TSet<const FDataflowNode*> NodesWithError;
		TSet<const FDataflowNode*> NodesFailed;
	};

	struct FContextScopedCallstack
	{
	public:
		DATAFLOWCORE_API FContextScopedCallstack(FContext& InContext, const FDataflowConnection* InConnection);
		DATAFLOWCORE_API ~FContextScopedCallstack();

		bool IsLoopDetected() const { return bLoopDetected; }

	private:
		bool bLoopDetected;
		FContext& Context;
		const FDataflowConnection* Connection;
	};

#define DATAFLOW_CONTEXT_INTERNAL(PARENTTYPE, TYPENAME)														\
	typedef PARENTTYPE Super;																				\
	static FName StaticType() { return FName(#TYPENAME); }													\
	virtual bool IsA(FName InType) const override { return InType==StaticType() || Super::IsA(InType); }	\
	virtual FName GetType() const override { return StaticType(); }

	class FContextSingle : public FContext
	{

	public:
		DATAFLOW_CONTEXT_INTERNAL(FContext, FContextSingle);

		FContextSingle() = default;

		virtual void SetDataImpl(FContextCacheKey Key, TUniquePtr<FContextCacheElementBase>&& DataStoreEntry) override
		{
			DataStore.Emplace(Key, MoveTemp(DataStoreEntry));
		}

		virtual const TUniquePtr<FContextCacheElementBase>* GetDataImpl(FContextCacheKey Key) const override
		{
			return DataStore.Find(Key);
		}

		virtual bool HasDataImpl(FContextCacheKey Key, FTimestamp InTimestamp = FTimestamp::Invalid) const override
		{
			return DataStore.Contains(Key) && (DataStore[Key]->GetTimestamp() >= InTimestamp);
		}

		virtual bool IsEmptyImpl() const override
		{
			return DataStore.IsEmpty();
		}

		DATAFLOWCORE_API virtual void Evaluate(const FDataflowNode* Node, const FDataflowOutput* Output) override;
		DATAFLOWCORE_API virtual bool Evaluate(const FDataflowOutput& Connection) override;

	};
	
	class FContextThreaded : public FContext
	{
		TSharedPtr<FCriticalSection> CacheLock;

	public:
		DATAFLOW_CONTEXT_INTERNAL(FContext, FContextThreaded);


		FContextThreaded()
			: FContext()
		{
			CacheLock = MakeShared<FCriticalSection>();
		}

		virtual void SetDataImpl(FContextCacheKey Key, TUniquePtr<FContextCacheElementBase>&& DataStoreEntry) override
		{
			CacheLock->Lock(); ON_SCOPE_EXIT { CacheLock->Unlock(); };
			

			// Threaded evaluation can only set an output once per context evaluation. Otherwise
			// downstream nodes that are extracting the data will get currupted store entries. 
			TUniquePtr<FContextCacheElementBase>* CurrentData = DataStore.Find(Key);
			if (!CurrentData || !(*CurrentData) || (*CurrentData)->GetTimestamp() < DataStoreEntry->GetTimestamp())
			{
				DataStore.Emplace(Key, MoveTemp(DataStoreEntry));
			}
		}

		virtual const TUniquePtr<FContextCacheElementBase>* GetDataImpl(FContextCacheKey Key) const override
		{
			CacheLock->Lock(); ON_SCOPE_EXIT { CacheLock->Unlock(); };
			
			return DataStore.Find(Key);
		}

		virtual bool HasDataImpl(FContextCacheKey Key, FTimestamp InTimestamp = FTimestamp::Invalid) const override
		{
			CacheLock->Lock(); ON_SCOPE_EXIT { CacheLock->Unlock(); };
			
			return DataStore.Contains(Key) && DataStore[Key]->GetTimestamp() >= InTimestamp;
		}

		virtual bool IsEmptyImpl() const override
		{
			return DataStore.IsEmpty();
		}

		DATAFLOWCORE_API virtual void Evaluate(const FDataflowNode* Node, const FDataflowOutput* Output) override;
		DATAFLOWCORE_API virtual bool Evaluate(const FDataflowOutput& Connection) override;

	};

	// cache classes implemetation 
	// this needs to be after the FContext definition because they access its methods

	template<class T>
	const T& TContextCacheElement<T>::GetData(const FContext& Context, const FProperty* PropertyIn, const T& Default) const
	{
		return Data;
	}

	template<class T>
	TUniquePtr<FContextCacheElementBase> TContextCacheElement<T>::CreateReference(FContextCacheKey InReferenceDataKey) const
	{
		return MakeUnique<TContextCacheElementReference<T>>(GetNodeGuid(), GetProperty(), InReferenceDataKey, GetNodeHash(), GetTimestamp());
	}

	template<class T>
	TUniquePtr<FContextCacheElementBase> TContextCacheElement<T>::Clone(const FContext& Context) const
	{
		return MakeUnique<TContextCacheElement<T>>(*this);
	}

	template<class T>
	const T& TContextCacheElementReference<T>::GetData(const FContext& Context, const FProperty* PropertyIn, const T& Default) const
	{
		return Context.GetData(DataKey, PropertyIn, Default);
	}

	template<class T>
	const void* TContextCacheElementReference<T>::GetUntypedData(const FContext& Context, const FProperty* PropertyIn) const
	{
		return Context.GetUntypedData(DataKey, PropertyIn);
	}

	template<class T>
	TUniquePtr<FContextCacheElementBase> TContextCacheElementReference<T>::CreateReference(FContextCacheKey InReferenceDataKey) const
	{
		return MakeUnique<TContextCacheElementReference<T>>(GetNodeGuid(), GetProperty(), InReferenceDataKey, GetNodeHash(), GetTimestamp());
	}

	template<class T>
	TUniquePtr<FContextCacheElementBase> TContextCacheElementReference<T>::Clone(const FContext& Context) const
	{
		if (const TUniquePtr<FContextCacheElementBase>* ReferencedCacheEntry = Context.GetDataImpl(DataKey))
		{
			if (ReferencedCacheEntry && ReferencedCacheEntry->IsValid())
			{
				return (*ReferencedCacheEntry)->Clone(Context);
			}
		}
		return MakeUnique<FContextCacheElementNull>(GetNodeGuid(), GetProperty(), FContextCacheKey(), GetNodeHash(), GetTimestamp());
	}

	inline TUniquePtr<FContextCacheElementBase> FContextCacheElementNull::CreateReference(FContextCacheKey InReferenceDataKey) const
	{
		// a null entry will always return a null entry as a reference
		return MakeUnique<FContextCacheElementNull>(GetNodeGuid(), GetProperty(), InReferenceDataKey, GetNodeHash(), GetTimestamp());
	}


	TUniquePtr<FContextCacheElementBase> FContextCacheElementNull::Clone(const FContext& Context) const
	{
		return MakeUnique<FContextCacheElementNull>(GetNodeGuid(), GetProperty(), FContextCacheKey(), GetNodeHash(), GetTimestamp());
	}

	template<class T>
	TUniquePtr<FContextCacheElementBase> TContextCacheElementUObject<T>::CreateReference(FContextCacheKey InReferenceDataKey) const
	{
		return MakeUnique<TContextCacheElementReference<T>>(GetNodeGuid(), GetProperty(), InReferenceDataKey, GetNodeHash(), GetTimestamp());
	}

	template<class T>
	TUniquePtr<FContextCacheElementBase> TContextCacheElementUObject<T>::Clone(const FContext& Context) const
	{
		return MakeUnique<TContextCacheElementUObject<T>>(*this);
	}

	template<class T>
	TUniquePtr<FContextCacheElementBase> TContextCacheElementUObjectArray<T>::CreateReference(FContextCacheKey InReferenceDataKey) const
	{
		return MakeUnique<TContextCacheElementReference<T>>(GetNodeGuid(), GetProperty(), InReferenceDataKey, GetNodeHash(), GetTimestamp());
	}

	template<class T>
	TUniquePtr<FContextCacheElementBase> TContextCacheElementUObjectArray<T>::Clone(const FContext& Context) const
	{
		return MakeUnique<TContextCacheElementUObjectArray<T>>(*this);
	}
}


