// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGCommon.h"

#include "UObject/ObjectPtr.h"

#include "PCGDataPtrWrapper.generated.h"

class UPCGData;

/** Wrapper to do ref-counting inside of FPCGDataCollection, so we can release temporary resources earlier. */
USTRUCT()
struct PCG_API FPCGDataPtrWrapper
{
	friend struct FPCGDataCollection;

	GENERATED_BODY()

	FPCGDataPtrWrapper() = default;
	~FPCGDataPtrWrapper();
	FPCGDataPtrWrapper(const FPCGDataPtrWrapper& InWrapper);
	FPCGDataPtrWrapper(FPCGDataPtrWrapper&& InWrapper);
	FPCGDataPtrWrapper& operator=(const FPCGDataPtrWrapper& InWrapper);
	FPCGDataPtrWrapper& operator=(FPCGDataPtrWrapper&& InWrapper);

	FPCGDataPtrWrapper(const UPCGData* InData);
	FPCGDataPtrWrapper& operator=(const UPCGData* InData);

	operator const UPCGData* () const { return Data; }
	const UPCGData* operator->() const { return Data; }
	const UPCGData* Get() const { return Data; }
	const TObjectPtr<const UPCGData> GetObjectPtr() const { return Data; }

	template<typename Class>
	bool IsA() const
	{
		return Data && Data.IsA<Class>();
	}

	bool Serialize(FArchive& Ar);
	bool ImportTextItem(const TCHAR*& Buffer, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText);
	bool SerializeFromMismatchedTag(const FPropertyTag& Tag, FStructuredArchive::FSlot Slot);

protected:
	static void IncRefCount(const UPCGData* InData);
	static void DecRefCount(const TWeakObjectPtr<const UPCGData>& InWeakData);

	void IncRefCount();
	void DecRefCount();

protected:
	UPROPERTY(VisibleAnywhere, Category = Data)
	TObjectPtr<const UPCGData> Data = nullptr;

	// Weakptr to be able to make sure we don't try to decrement collection ref count if the data was already destroyed.
	// Normally, we don't really need it, except that in some cases the order of deletion isn't easily guaranteed, and enforcing BeginDestroy implementation
	// in every user of the FPCGDataCollection class seems like a tall order.
	TWeakObjectPtr<const UPCGData> WeakData;
};

template<>
struct TStructOpsTypeTraits<FPCGDataPtrWrapper> : public TStructOpsTypeTraitsBase2<FPCGDataPtrWrapper>
{
	enum
	{
		WithStructuredSerializeFromMismatchedTag = true,
		WithSerializer = true,
		WithImportTextItem = true
	};
};

template<typename To>
FORCEINLINE TCopyQualifiersFromTo_T<const TObjectPtr<const UPCGData>, To>* Cast(const FPCGDataPtrWrapper& InSrc)
{
	return Cast<To>(InSrc.GetObjectPtr());
}

template<typename To>
FORCEINLINE TCopyQualifiersFromTo_T<const TObjectPtr<const UPCGData>, To>* CastChecked(const FPCGDataPtrWrapper& InSrc, ECastCheckedType::Type CheckType = ECastCheckedType::NullChecked)
{
	return CastChecked<To>(InSrc.GetObjectPtr(), CheckType);
}