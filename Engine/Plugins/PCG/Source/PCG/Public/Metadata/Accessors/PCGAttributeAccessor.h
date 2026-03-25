// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IPCGAttributeAccessorTpl.h"

#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeGeneric.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Metadata/PCGMetadataDomain.h"

#define LOCTEXT_NAMESPACE "PCGAttributeAccessor"

/**
* Templated accessor class for attributes. Will wrap around a typed attribute.
* Key supported: MetadataEntryKey and Points
*/
template <typename T, typename UnderlyingAccessor>
class FPCGAttributeAccessorBase : public IPCGAttributeAccessorT<FPCGAttributeAccessorBase<T, UnderlyingAccessor>>
{
public:
	using Type = T;
	using Super = IPCGAttributeAccessorT<FPCGAttributeAccessorBase<T, UnderlyingAccessor>>;
	
protected:
	// Can't write if metadata is null
	FPCGAttributeAccessorBase(FPCGMetadataAttributeBase* InAttribute, FPCGMetadataDomain* InMetadataDomain, bool bForceReadOnly = false)
		: Super(/*bInReadOnly=*/ InMetadataDomain == nullptr || bForceReadOnly)
		, Attribute(InAttribute)
		, MetadataDomain(InMetadataDomain)
	{
		check(InAttribute && (!InMetadataDomain || InAttribute->GetMetadataDomain() == InMetadataDomain));
	}

	FPCGAttributeAccessorBase(const FPCGMetadataAttributeBase* InAttribute, const FPCGMetadataDomain* InMetadataDomain, bool bForceReadOnly = false)
		: Super(/*bInReadOnly=*/ true)
		, Attribute(const_cast<FPCGMetadataAttributeBase*>(InAttribute))
		, MetadataDomain(const_cast<FPCGMetadataDomain*>(InMetadataDomain))
	{
		check(InAttribute && (!InMetadataDomain || InAttribute->GetMetadataDomain() == InMetadataDomain));
	}
	
public:
	bool GetRangeImpl(TArrayView<T> OutValues, int32 Index, const IPCGAttributeAccessorKeys& Keys) const
	{
		TArray<const PCGMetadataEntryKey*, TInlineAllocator<256>> EntryKeyPtrs;
		EntryKeyPtrs.SetNumUninitialized(OutValues.Num());

		TArrayView<const PCGMetadataEntryKey*> EntryKeysView(EntryKeyPtrs);
		if (!Keys.GetKeys<PCGMetadataEntryKey>(Index, EntryKeysView))
		{
			return false;
		}

		TArray<PCGMetadataEntryKey, TInlineAllocator<256>> EntryKeys;
		EntryKeys.Reserve(EntryKeyPtrs.Num());
		Algo::Transform(EntryKeyPtrs, EntryKeys, [](const PCGMetadataEntryKey* KeyPtr) { return *KeyPtr; });

		static_cast<const UnderlyingAccessor&>(*this).GetValuesFromItemKeys(TArrayView<PCGMetadataEntryKey>(EntryKeys), OutValues);

		return true;
	}

	bool SetRangeImpl(TArrayView<const T> InValues, int32 Index, IPCGAttributeAccessorKeys& Keys, EPCGAttributeAccessorFlags Flags)
	{
		if (EnumHasAnyFlags(Flags, EPCGAttributeAccessorFlags::AllowSetDefaultValue) && Keys.GetNum() == 1)
		{
			PCGMetadataEntryKey* EntryKey = nullptr;
			Keys.GetKey(EntryKey);

			if (EntryKey && *EntryKey == PCGInvalidEntryKey)
			{
				check(!InValues.IsEmpty())
				static_cast<UnderlyingAccessor&>(*this).SetDefaultValue(InValues[0]);
				return true;
			}
		}

		TArray<PCGMetadataEntryKey*, TInlineAllocator<512>> EntryKeys;
		EntryKeys.SetNumUninitialized(InValues.Num());
		TArrayView<PCGMetadataEntryKey*> EntryKeysView(EntryKeys);

		int32 Start = Index;

		if (!bWasPrepared || PCG::Private::MetadataTraits<T>::CompressData)
		{
			if (!Prepare(Keys, InValues.Num(), /*bCanReuseEntryKeys=*/EnumHasAnyFlags(Flags, EPCGAttributeAccessorFlags::AllowReuseMetadataEntryKey), Index, /*bPreallocateValues=*/false, &EntryKeysView, &Start))
			{
				return false;
			}

			{
				//TRACE_CPUPROFILER_EVENT_SCOPE(FPCGAttributeAccessor::SetRangeImpl::SetValues);
				static_cast<UnderlyingAccessor&>(*this).SetValues(EntryKeys, InValues);
			}
		}
		else
		{
			check(StartIndex != INDEX_NONE);
			//TRACE_CPUPROFILER_EVENT_SCOPE(FPCGAttributeAccessor::SetRangeImpl::SetValues);
			static_cast<UnderlyingAccessor&>(*this).SetValues_TryLockless(EntryKeys, InValues, StartIndex + Start);
		}

		return true;
	}

	virtual bool IsAttribute() const override { return true; }

	bool Prepare(IPCGAttributeAccessorKeys& Keys, int32 Count, const bool bCanReuseEntryKeys, int32 Index, bool bPreallocateValues, TArrayView<PCGMetadataEntryKey*>* OutEntryKeys = nullptr, int32* OutStartIndex = nullptr)
	{
		//TRACE_CPUPROFILER_EVENT_SCOPE(FPCGAttributeAccessor::Prepare);
		
		if (!MetadataDomain || Super::IsReadOnly())
		{
			PCGLog::LogWarningOnGraph(LOCTEXT("ReadOnlyInvalidPrepare", "Try to prepare an attribute accessor with a read only accessor. This is invalid."));
			return false;		
		}

		const bool bSupportsMultiEntries = MetadataDomain->SupportsMultiEntries();
		if (!bSupportsMultiEntries && Count > 1)
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("InvalidDomain", "Try to prepare multiple values to set in an attribute from a domain that doesn't support multi entries ({0})"), FText::FromString(MetadataDomain->GetDomainID().DebugName.ToString())));
			return false;
		}

		check(!OutEntryKeys || OutEntryKeys->Num() == Count);

		TArray<PCGMetadataEntryKey*, TInlineAllocator<512>> EntryKeys;
		TArrayView<PCGMetadataEntryKey*> EntryKeysView;
		if (!OutEntryKeys)
		{
			EntryKeys.SetNumUninitialized(Count);
			EntryKeysView = TArrayView<PCGMetadataEntryKey*>(EntryKeys);
		}
		else
		{
			EntryKeysView = *OutEntryKeys;
		}

		if (!Keys.GetKeys<PCGMetadataEntryKey>(Index, EntryKeysView))
		{
			return false;
		}

		TArray<PCGMetadataEntryKey*, TInlineAllocator<512>> EntriesToSet;
		EntriesToSet.Reserve(Count);

		// Implementation note: this is a stripped down version of UPCGMetadata::InitializeOnSet
		for (int EntryIndex = 0; EntryIndex < EntryKeysView.Num(); ++EntryIndex)
		{
			PCGMetadataEntryKey& EntryKey = *EntryKeysView[EntryIndex];
			if (EntryKey == PCGInvalidEntryKey || (EntryKey < MetadataDomain->GetItemKeyCountForParent() && !bCanReuseEntryKeys))
			{
				EntriesToSet.Add(&EntryKey);
			}
		}

		if (!EntriesToSet.IsEmpty())
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FPCGAttributeAccessor::Prepare::AddEntriesInPlace);
			if (bSupportsMultiEntries || (MetadataDomain->GetItemCountForChild() == 0 && ensure(EntriesToSet.Num() == 1)))
			{
				MetadataDomain->AddEntriesInPlace(EntriesToSet);
			}
			else if (!bSupportsMultiEntries && ensure(EntriesToSet.Num() == 1))
			{
				*(EntriesToSet[0]) = PCGFirstEntryKey;
			}
		}

		if (bPreallocateValues && ensure(!bWasPrepared))
		{
			const int32 TempStartIndex = static_cast<UnderlyingAccessor&>(*this).PreallocateValues(EntryKeysView, /*bLockless=*/false);
			if (OutStartIndex)
			{
				*OutStartIndex = TempStartIndex;
			}
		}

		return true;
	}

	virtual void Prepare(IPCGAttributeAccessorKeys& Keys, int32 Count, const bool bCanReuseEntryKeys) override
	{
		if (!ensure(!bWasPrepared))
		{
			return;
		}

		static_cast<UnderlyingAccessor&>(*this).PrepareAttribute(Count);
		bWasPrepared = Prepare(Keys, Count, bCanReuseEntryKeys, /*Index=*/0, /*bPreallocateValues=*/true, /*OutEntryKeys=*/nullptr, &StartIndex);
	}

protected:
	FPCGMetadataAttributeBase* Attribute = nullptr;
	FPCGMetadataDomain* MetadataDomain = nullptr;
	bool bWasPrepared = false;
	int32 StartIndex = INDEX_NONE;
};

template <typename T>
class FPCGAttributeAccessor : public FPCGAttributeAccessorBase<T, FPCGAttributeAccessor<T>>
{
public:
	using Super = FPCGAttributeAccessorBase<T, FPCGAttributeAccessor<T>>;
	
	// Can't write if metadata is null
	FPCGAttributeAccessor(FPCGMetadataAttribute<T>* InAttribute, FPCGMetadataDomain* InMetadataDomain, bool bForceReadOnly = false)
		: Super(InAttribute, InMetadataDomain, bForceReadOnly)
	{
	}

	FPCGAttributeAccessor(const FPCGMetadataAttribute<T>* InAttribute, const FPCGMetadataDomain* InMetadataDomain, bool bForceReadOnly = false)
		: Super(InAttribute, InMetadataDomain, bForceReadOnly)
	{
	}
	
	void GetValuesFromItemKeys(TArrayView<PCGMetadataEntryKey> EntryKeys, TArrayView<T> OutValues) const
	{
		static_cast<const FPCGMetadataAttribute<T>*>(this->Attribute)->GetValuesFromItemKeys(EntryKeys, OutValues);
	}

	void SetDefaultValue(const T& Value)
	{
		static_cast<FPCGMetadataAttribute<T>*>(this->Attribute)->SetDefaultValue(Value);
	}

	void SetValues(TArrayView<const PCGMetadataEntryKey * const> ItemKeys, const TArrayView<const T>& InValues)
	{
		static_cast<FPCGMetadataAttribute<T>*>(this->Attribute)->SetValues(ItemKeys, InValues);
	}

	void SetValues_TryLockless(TArrayView<PCGMetadataEntryKey*> ItemKeys, const TArrayView<const T>& InValues, int32 StartIndex)
	{
		static_cast<FPCGMetadataAttribute<T>*>(this->Attribute)->SetValues_TryLockless(ItemKeys, InValues, StartIndex);
	}

	int32 PreallocateValues(TArrayView<PCGMetadataEntryKey*> EntryKeys, bool bLockless)
	{
		return static_cast<FPCGMetadataAttribute<T>*>(this->Attribute)->PreallocateValues(EntryKeys, bLockless);
	}

	void PrepareAttribute(int32 Count)
	{
		static_cast<FPCGMetadataAttribute<T>*>(this->Attribute)->Prepare(Count);
	}
};

template <typename T>
class FPCGAttributeGenericAccessor : public FPCGAttributeAccessorBase<T, FPCGAttributeGenericAccessor<T>>
{
public:
	using Super = FPCGAttributeAccessorBase<T, FPCGAttributeGenericAccessor<T>>;
	
	// Can't write if metadata is null
	FPCGAttributeGenericAccessor(FPCGMetadataAttributeGeneric* InAttribute, FPCGMetadataDomain* InMetadataDomain, bool bForceReadOnly = false)
		: Super(InAttribute, InMetadataDomain, bForceReadOnly)
	{
		this->UnderlyingDesc = InAttribute->GetAttributeDesc();
		this->UnderlyingType = static_cast<int16>(this->UnderlyingDesc.ValueType);
	}

	FPCGAttributeGenericAccessor(const FPCGMetadataAttributeGeneric* InAttribute, const FPCGMetadataDomain* InMetadataDomain, bool bForceReadOnly = false)
		: Super(InAttribute, InMetadataDomain, bForceReadOnly)
	{
		this->UnderlyingDesc = InAttribute->GetAttributeDesc();
		this->UnderlyingType = static_cast<int16>(this->UnderlyingDesc.ValueType);
	}
	
	virtual bool GetRangeVirtual(PCG::Private::FOutValues OutValues, int32 Count, int32 Index, const IPCGAttributeAccessorKeys& Keys) const override
	{
		const FPCGMetadataAttributeGeneric* ThisAttribute = static_cast<const FPCGMetadataAttributeGeneric*>(this->Attribute);
		
		TArray<const PCGMetadataEntryKey*, TInlineAllocator<256>> EntryKeyPtrs;
		EntryKeyPtrs.SetNumUninitialized(Count);

		TArrayView<const PCGMetadataEntryKey*> EntryKeysView(EntryKeyPtrs);
		if (!Keys.GetKeys<PCGMetadataEntryKey>(Index, EntryKeysView))
		{
			return false;
		}

		TArray<PCGMetadataEntryKey, TInlineAllocator<256>> EntryKeys;
		EntryKeys.Reserve(EntryKeyPtrs.Num());
		Algo::Transform(EntryKeyPtrs, EntryKeys, [](const PCGMetadataEntryKey* KeyPtr) { return *KeyPtr; });
		
		TArray<PCGMetadataValueKey> ValueKeys;
		ThisAttribute->GetValueKeys(PCGValueRangeHelpers::MakeConstValueRange<PCGMetadataEntryKey>(EntryKeys), ValueKeys);
		ThisAttribute->GetValues_Internal(ValueKeys, MoveTemp(OutValues));

		return true;
	}
	
	virtual bool SetRangeVirtual(PCG::Private::FInValues InValues, int32 Count, int32 Index, IPCGAttributeAccessorKeys& Keys, EPCGAttributeAccessorFlags Flags) override
	{
		FPCGMetadataAttributeGeneric* ThisAttribute = static_cast<FPCGMetadataAttributeGeneric*>(this->Attribute);
		
		if (EnumHasAnyFlags(Flags, EPCGAttributeAccessorFlags::AllowSetDefaultValue) && Keys.GetNum() == 1)
		{
			PCGMetadataEntryKey* EntryKey = nullptr;
			Keys.GetKey(EntryKey);

			if (EntryKey && *EntryKey == PCGInvalidEntryKey)
			{
				check(Count > 0);
				ThisAttribute->AddValues_Internal(InValues, 1, /*bExistingIndex=*/PCG::Private::ExistingIndexForDefaultValue);
				return true;
			}
		}

		TArray<PCGMetadataEntryKey*, TInlineAllocator<512>> EntryKeys;
		EntryKeys.SetNumUninitialized(Count);
		TArrayView<PCGMetadataEntryKey*> EntryKeysView(EntryKeys);

		// Not const because it can be modified by Prepare
		int32 Start = Index;

		if (!this->bWasPrepared || ThisAttribute->DoesCompressData())
		{
			if (!Super::Prepare(Keys, Count, /*bCanReuseEntryKeys=*/EnumHasAnyFlags(Flags, EPCGAttributeAccessorFlags::AllowReuseMetadataEntryKey), Index, /*bPreallocateValues=*/true, &EntryKeysView, &Start))
			{
				return false;
			}

			TArray<PCGMetadataValueKey> ValueKeys;
			
			if (ThisAttribute->DoesCompressData() && ensure(InValues.IsType<PCG::Private::FInValuesByValue>()))
			{
				ValueKeys = ThisAttribute->AddCompressedValues(InValues.Get<PCG::Private::FInValuesByValue>(), Count);
			}
			else
			{
				ValueKeys = ThisAttribute->AddValues_Internal(InValues, Count, /*bExistingIndex=*/Start);
			}
			
			ThisAttribute->SetValuesFromValueKeys(EntryKeys, ValueKeys);
		}
		else
		{
			check(this->StartIndex != INDEX_NONE);
			ThisAttribute->AddValues_Internal(InValues, Count, /*bExistingIndex=*/this->StartIndex + Start, /*bLockless=*/true);
		}

		return true;
	}
	
	void GetValuesFromItemKeys(TArrayView<PCGMetadataEntryKey> EntryKeys, TArrayView<T> OutValues) const
	{
		static_cast<const FPCGMetadataAttributeGeneric*>(this->Attribute)->GetValuesFromItemKeys(EntryKeys, OutValues);
	}

	void SetDefaultValue(const T& Value)
	{
		static_cast<FPCGMetadataAttributeGeneric*>(this->Attribute)->SetDefaultValue(Value);
	}

	void SetValues(TArrayView<const PCGMetadataEntryKey * const> ItemKeys, const TArrayView<const T>& InValues)
	{
		static_cast<FPCGMetadataAttributeGeneric*>(this->Attribute)->SetValues(ItemKeys, InValues);
	}

	void SetValues_TryLockless(TArrayView<PCGMetadataEntryKey*> ItemKeys, const TArrayView<const T>& InValues, int32 StartIndex)
	{
		static_cast<FPCGMetadataAttributeGeneric*>(this->Attribute)->SetValues_TryLockless(ItemKeys, InValues, StartIndex);
	}

	int32 PreallocateValues(TArrayView<PCGMetadataEntryKey*> EntryKeys, bool bLockless)
	{
		return static_cast<FPCGMetadataAttributeGeneric*>(this->Attribute)->PreallocateValues(EntryKeys, bLockless);
	}

	void PrepareAttribute(int32 Count)
	{
		static_cast<FPCGMetadataAttributeGeneric*>(this->Attribute)->Prepare(Count);
	}
};

#undef LOCTEXT_NAMESPACE