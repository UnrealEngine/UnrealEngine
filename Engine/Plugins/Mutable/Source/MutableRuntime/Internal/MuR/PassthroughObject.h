// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/TVariant.h"
#include "MuR/Serialisation.h"


namespace UE::Mutable::Private
{
	class FPassthroughObjectLoader;
	
	using PASSTHROUGH_ID = uint32;
	static_assert(sizeof(PASSTHROUGH_ID) == 4); // Passthrough object Ids are stored in the program as uint32

	constexpr PASSTHROUGH_ID PASSTHROUGH_ID_INVALID = TNumericLimits<PASSTHROUGH_ID>::Max();
	
	MUTABLERUNTIME_API PASSTHROUGH_ID GetPassthroughId(const TSoftObjectPtr<UObject>& SoftObjectPtr);

	template<typename T>
	class TPassthroughObjectPtr
	{
		friend FPassthroughObjectLoader;
		template<class U> friend class TPassthroughObjectPtr;

	public:
		TPassthroughObjectPtr() : Resource(MakeShared<TVariant<TStrongObjectPtr<UObject>, PASSTHROUGH_ID>>())
		{
			Resource->Set<PASSTHROUGH_ID>(PASSTHROUGH_ID_INVALID);
		}
		
		TPassthroughObjectPtr(PASSTHROUGH_ID Id) : Resource(MakeShared<TVariant<TStrongObjectPtr<UObject>, PASSTHROUGH_ID>>())
		{
			Resource->Set<PASSTHROUGH_ID>(Id);
		}

		TPassthroughObjectPtr(T* Object) : Resource(MakeShared<TVariant<TStrongObjectPtr<UObject>, PASSTHROUGH_ID>>())
		{
			Resource->Set<TStrongObjectPtr<UObject>>(TStrongObjectPtr<UObject>(Object));
		}

		TPassthroughObjectPtr(const TPassthroughObjectPtr& Other) : Resource(Other.Resource)
		{
		}

		template<typename U>
		TPassthroughObjectPtr(const TPassthroughObjectPtr<U>& Other) : Resource(Other.Resource)
		{
		}

		TPassthroughObjectPtr(TPassthroughObjectPtr&& Other) : Resource(Other.Resource)
		{
			Other.Resource = MakeShared<TVariant<TStrongObjectPtr<UObject>, PASSTHROUGH_ID>>();
		}
		
		TPassthroughObjectPtr& operator=(const TPassthroughObjectPtr& Other)
		{
			Resource = Other.Resource;
			return *this;
		}
		
		TPassthroughObjectPtr& operator=(TPassthroughObjectPtr&& Other)
		{
			Resource = Other.Resource;
			Other.Resource = MakeShared<TVariant<TStrongObjectPtr<UObject>, PASSTHROUGH_ID>>();
			return *this;
		}

		bool operator==(const TPassthroughObjectPtr& Other) const
		{
			return Resource.Get() == Other.Resource.Get();
		}

		friend uint32 GetTypeHash(const TPassthroughObjectPtr& Object)
		{
			uint32 Hash = GetTypeHash(Object.Resource);
			return Hash;
		}

		bool IsResolved() const
		{
			return Resource->IsType<TStrongObjectPtr<UObject>>();
		}
		
		T* Get() const
		{
			if (Resource->IsType<PASSTHROUGH_ID>())
			{
				return nullptr;
			}
			
			UObject* Object = Resource->Get<TStrongObjectPtr<UObject>>().Get();
			if (!Object)
			{
				return nullptr;
			}

			return CastChecked<T>(Object);
		}

		PASSTHROUGH_ID GetId() const
		{
			return Resource->Get<PASSTHROUGH_ID>(); 
		}

		PASSTHROUGH_ID Reset()
		{
			PASSTHROUGH_ID Id = PASSTHROUGH_ID_INVALID; 
			
			if (Resource->IsType<PASSTHROUGH_ID>())
			{
				Id = Resource->Get<PASSTHROUGH_ID>();
				}
			
			Resource = MakeShared<TVariant<TStrongObjectPtr<UObject>, PASSTHROUGH_ID>>();
			return Id; 
		}
		
		bool IsValid() const
		{
			return Resource->IsType<TStrongObjectPtr<UObject>>() || Resource->Get<PASSTHROUGH_ID>() != PASSTHROUGH_ID_INVALID;
		}
		
		explicit operator bool() const
		{
			return IsValid();
		}
	
	private:
		TSharedRef<TVariant<TStrongObjectPtr<UObject>, PASSTHROUGH_ID>> Resource;
	};	
	
	
	class FPassthroughObjectLoader
	{
	public:
		template<typename T>
		TPassthroughObjectPtr<T> FindChecked(PASSTHROUGH_ID Id)
		{
			if (Id == PASSTHROUGH_ID_INVALID)
			{
				return {};
			}
			else
			{
				return PassthroughObjects.FindChecked(Id);
			}
		}
		
		template<typename T>
		void Add(PASSTHROUGH_ID Id)
		{
			if (Id != PASSTHROUGH_ID_INVALID)
			{
				PassthroughObjects.Add(Id, TPassthroughObjectPtr<T>(Id));
			}
		}

		MUTABLERUNTIME_API void Load(const TMap<PASSTHROUGH_ID, TSoftObjectPtr<UObject>>& ResolutionMap, TArray<FSoftObjectPath>& AssetsToStream) const;

		MUTABLERUNTIME_API void Resolve(TMap<PASSTHROUGH_ID, TSoftObjectPtr<UObject>>& ResolutionMap);

	private:
		TMap<PASSTHROUGH_ID, TPassthroughObjectPtr<UObject>> PassthroughObjects;
	};
}
