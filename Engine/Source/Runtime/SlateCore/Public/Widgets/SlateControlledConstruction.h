// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "SlateGlobals.h"
#include "Types/SlateAttributeDescriptor.h"
#include "Templates/Identity.h"

enum class ESPMode : uint8;
class FSlateControlledConstruction;
namespace SharedPointerInternals
{
	template <typename ObjectType, ESPMode Mode>
	class TIntrusiveReferenceController;
}

/** */
#define SLATE_DECLARE_WIDGET(WidgetType, ParentType) \
	SLATE_DECLARE_WIDGET_IMPL(WidgetType, ParentType, false, NO_API)

#define SLATE_DECLARE_WIDGET_SUPPORTING_INVALIDATION(WidgetType, ParentType) \
	SLATE_DECLARE_WIDGET_IMPL(WidgetType, ParentType, true, NO_API)


#define SLATE_DECLARE_WIDGET_API(WidgetType, ParentType, ModuleApiDefine) \
	SLATE_DECLARE_WIDGET_IMPL(WidgetType, ParentType, false, ModuleApiDefine)

#define SLATE_DECLARE_WIDGET_SUPPORTING_INVALIDATION_API(WidgetType, ParentType, ModuleApiDefine) \
	SLATE_DECLARE_WIDGET_IMPL(WidgetType, ParentType, true, ModuleApiDefine)


#define SLATE_DECLARE_WIDGET_IMPL(WidgetType, ParentType, bInSupportsInvalidation, ModuleApiDefine) \
	private: \
		using Super = ParentType; \
		using ThisClass = WidgetType; \
		using PrivateThisType = WidgetType; \
		using PrivateParentType = ParentType; \
		template<class WidgetType, bool bIsUserWidget> \
		friend struct TWidgetAllocator; \
		template <typename ObjectType, ESPMode Mode> \
		friend class SharedPointerInternals::TIntrusiveReferenceController; /* Shouldn't really forward-declare this to allow MakeShared to work, but is for legacy reasons */ \
		static const FSlateWidgetClassData& GetPrivateWidgetClass() \
		{ \
			static FSlateWidgetClassData WidgetClassDataInstance = FSlateWidgetClassData(TIdentity<ParentType>(), #WidgetType, bInSupportsInvalidation, &WidgetType::PrivateRegisterAttributes); \
			return WidgetClassDataInstance; \
		} \
		static ModuleApiDefine void PrivateRegisterAttributes(FSlateAttributeInitializer&); \
	public: \
		static const FSlateWidgetClassData& StaticWidgetClass() { return GetPrivateWidgetClass(); } \
		virtual const FSlateWidgetClassData& GetWidgetClass() const override { return GetPrivateWidgetClass(); } \
	private:


#define SLATE_IMPLEMENT_WIDGET(WidgetType) \
	FSlateWidgetClassRegistration ClassRegistration__##WidgetType = WidgetType::StaticWidgetClass();

/** */
class FSlateWidgetClassData
{
private:
	friend FSlateControlledConstruction;

	FSlateWidgetClassData(FName InWidgetTypeName)
		: WidgetType(InWidgetTypeName)
#if UE_SLATE_WITH_DYNAMIC_INVALIDATION
		, bSupportsInvalidation(false)
#endif
	{}

public:
	template<typename InWidgetParentType>
	FSlateWidgetClassData(TIdentity<InWidgetParentType>, FName InWidgetTypeName, bool bInSupportsInvalidation, void(*AttributeInitializer)(FSlateAttributeInitializer&))
		: WidgetType(InWidgetTypeName)
#if UE_SLATE_WITH_DYNAMIC_INVALIDATION
		, bSupportsInvalidation(bInSupportsInvalidation)
#endif
	{
		// Initialize the parent class if it's not already done
		const FSlateWidgetClassData& ParentWidgetClassData = InWidgetParentType::StaticWidgetClass();
		// Initialize the attribute descriptor
		FSlateAttributeInitializer Initializer = {Descriptor, ParentWidgetClassData.GetAttributeDescriptor()};
		(*AttributeInitializer)(Initializer);
	}

	const FSlateAttributeDescriptor& GetAttributeDescriptor() const { return Descriptor; };
	FName GetWidgetType() const { return WidgetType; }
#if UE_SLATE_WITH_DYNAMIC_INVALIDATION
	bool SupportsInvalidation() const { return bSupportsInvalidation; }
#endif

private:
	FSlateAttributeDescriptor Descriptor;
	FName WidgetType;
#if UE_SLATE_WITH_DYNAMIC_INVALIDATION
	bool bSupportsInvalidation;
#endif
};

/** */
struct FSlateWidgetClassRegistration
{
	FSlateWidgetClassRegistration(const FSlateWidgetClassData&) {}
};

/** */
class FSlateControlledConstruction
{
public:
	FSlateControlledConstruction() = default;
	virtual ~FSlateControlledConstruction() = default;

public:
	static const FSlateWidgetClassData& StaticWidgetClass()
	{
		static FSlateWidgetClassData Instance = FSlateWidgetClassData(TEXT("FSlateControlledConstruction"));
		return Instance;
	}
	virtual const FSlateWidgetClassData& GetWidgetClass() const = 0;
	
private:
	/** UI objects cannot be copy-constructed */
	FSlateControlledConstruction(const FSlateControlledConstruction& Other) = delete;
	
	/** UI objects cannot be copied. */
	void operator= (const FSlateControlledConstruction& Other) = delete;

	/** Widgets should only ever be constructed via SNew or SAssignNew */
	void* operator new ( const size_t InSize )
	{
		return FMemory::Malloc(InSize);
	}

	/** Widgets should only ever be constructed via SNew or SAssignNew */
	void* operator new ( const size_t InSize, void* Addr )
	{
		return Addr;
	}

	template<class WidgetType, bool bIsUserWidget>
	friend struct TWidgetAllocator;

	/* Shouldn't really forward-declare this to allow MakeShared to work, but is for legacy reasons */
	template <typename ObjectType, ESPMode Mode>
	friend class SharedPointerInternals::TIntrusiveReferenceController;

public:
	void operator delete(void* mem)
	{
		FMemory::Free(mem);
	}
};
