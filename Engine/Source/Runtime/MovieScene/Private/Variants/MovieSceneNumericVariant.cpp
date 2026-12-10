// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Variants/MovieSceneNumericVariant.h"
#include "Variants/MovieSceneNumericVariantGetter.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieSceneNumericVariant)

namespace UE::MovieScene::Private
{
	/** Pointer bits that are ignored by the hardware on platforms with top-byte-ignore (eg, Android arm64 tagged heap pointers) */
	static constexpr uint64 NumericVariantTopByteBits = 0xFF00000000000000u;

	/** Low bit within FMovieSceneNumericVariant::CUSTOMPTR_FlagBits that signifies the custom pointer had a top-byte tag that was stripped, and must be restored from ReferenceToSelf */
	static constexpr uint64 NumericVariantCustomPtrTopByteTagged = 0x0000000000000002u;

	/**
	 * True on platforms whose allocators hand out top-byte tagged pointers and whose hardware ignores the top byte (Android arm64 Top-Byte-Ignore).
	 * There the tag can be a memory tag that is checked on every access (eg, HWASan builds), so a tagged getter must only be accessed through its
	 * original pointer. Elsewhere no allocator returns a top-byte tagged pointer, and one may not be dereferenceable (eg, x64, Windows on Arm),
	 * so the untagged address is used.
	 */
	static constexpr bool bNumericVariantAccessThroughTaggedPointer = PLATFORM_ANDROID && PLATFORM_CPU_ARM_FAMILY;

	/**
	 * Returns the original (tagged) pointer that was assigned to the getter at UntaggedGetter, read from its ReferenceToSelf.
	 * Only the untagged address is stored in the variant, so this read cannot go through the original pointer. Under HWASan every instrumented
	 * access through the untagged address is a tag mismatch, so the read is done raw in an uninstrumented function (Top-Byte-Ignore makes the
	 * hardware access itself valid). ReferenceToSelf only ever holds a resolved raw pointer here, as late-resolved and remote object handles
	 * are not used in these builds.
	 * Hardware tag checking (MTE) cannot be bypassed this way: with MTE checking enabled this read would still fault. No UE configuration enables it.
	 */
#if USING_HW_ADDRESS_SANITISER && !UE_WITH_OBJECT_HANDLE_LATE_RESOLVE && !UE_WITH_REMOTE_OBJECT_HANDLE
	__attribute__((no_sanitize("hwaddress")))
	static UMovieSceneNumericVariantGetter* ReadOriginalGetterPointer(const UMovieSceneNumericVariantGetter* UntaggedGetter)
	{
		static_assert(sizeof(UntaggedGetter->ReferenceToSelf) == sizeof(UPTRINT), "ReferenceToSelf is expected to store a raw pointer");
		const volatile UPTRINT* ReferenceToSelfBits = reinterpret_cast<const volatile UPTRINT*>(&reinterpret_cast<const volatile uint8&>(UntaggedGetter->ReferenceToSelf));
		return reinterpret_cast<UMovieSceneNumericVariantGetter*>(*ReferenceToSelfBits);
	}
#else
	static UMovieSceneNumericVariantGetter* ReadOriginalGetterPointer(const UMovieSceneNumericVariantGetter* UntaggedGetter)
	{
		return UntaggedGetter->ReferenceToSelf.Get();
	}
#endif
}

bool operator==(const FMovieSceneNumericVariant& A, const FMovieSceneNumericVariant& B)
{
	if (A.IsLiteral() != B.IsLiteral())
	{
		return false;
	}
	else if (A.IsLiteral())
	{
		return *reinterpret_cast<const double*>(A.Data) == *reinterpret_cast<const double*>(B.Data);
	}
	else if (A.GetTypeBits() == B.GetTypeBits())
	{
		if (A.IsCustomPtr())
		{
			// Deep compare if possible.
			UMovieSceneNumericVariantGetter* PtrA = A.GetCustomPtr();
			UMovieSceneNumericVariantGetter* PtrB = B.GetCustomPtr();
			if (PtrA == PtrB)
			{
				return true;
			}

			if (PtrA && PtrB)
			{
				UClass* Class = PtrA->GetClass();
				if (Class == PtrB->GetClass())
				{
					for (TFieldIterator<FProperty> It(Class); It; ++It)
					{
						for (int32 i=0; i<It->ArrayDim; i++)
						{
							if (!It->Identical_InContainer(PtrA,PtrB,i,PPF_None))
							{
								return false;
							}
						}
					}
					return PtrA->AreNativePropertiesIdenticalTo(PtrB);
				}
			}
		}
		else
		{
			// Bitwise compare
			return 
				(*reinterpret_cast<const uint64*>(A.Data) & FMovieSceneNumericVariant::PAYLOAD_Bits) == 
				(*reinterpret_cast<const uint64*>(B.Data) & FMovieSceneNumericVariant::PAYLOAD_Bits);
		}
	}
	return false;
}

bool operator!=(const FMovieSceneNumericVariant& A, const FMovieSceneNumericVariant& B)
{
	return !(A == B);
}

FMovieSceneNumericVariant::FMovieSceneNumericVariant()
{
	Set(0.0);
}

FMovieSceneNumericVariant::FMovieSceneNumericVariant(double InValue)
{
	Set(InValue);
}

FMovieSceneNumericVariant::FMovieSceneNumericVariant(UMovieSceneNumericVariantGetter* InGetter)
{
	Set(InGetter);
}

FMovieSceneNumericVariant FMovieSceneNumericVariant::ShallowCopy() const
{
	// Bitwise copy
	FMovieSceneNumericVariant New(NoInit);
	FMemory::Memcpy(New.Data, this->Data, sizeof(Data));

#if UE_MOVIESCENE_WEAKNUMERICVARIANT_CHECKS
	New.WeakCustomGetter = this->WeakCustomGetter;
#endif
	return New;
}

FMovieSceneNumericVariant FMovieSceneNumericVariant::DeepCopy(UObject* NewOuter) const
{
	if (this->IsCustomPtr())
	{
		UMovieSceneNumericVariantGetter* Getter = this->GetCustomPtr();
		if (Getter)
		{
			Getter = DuplicateObject(Getter, NewOuter);
		}

		FMovieSceneNumericVariant New(Getter);

		if (this->HasCustomWeakPtrFlag())
		{
			New.MakeWeakUnsafe();
		}

		return New;
	}

	return ShallowCopy();
}

void FMovieSceneNumericVariant::Set(double InLiteralValue)
{
	*reinterpret_cast<double*>(Data) = InLiteralValue;

#if UE_MOVIESCENE_WEAKNUMERICVARIANT_CHECKS
	WeakCustomGetter = nullptr;
#endif
}

void FMovieSceneNumericVariant::Set(UMovieSceneNumericVariantGetter* InDynamicValue)
{
	// Platforms with top-byte-ignore (eg, Android arm64) can return heap pointers with a tag in the top byte. The tag does not fit
	// in our payload, so we store the untagged address and flag it so GetCustomPtr can return the original pointer from ReferenceToSelf.
	// The tag can be a checked memory tag (eg, HWASan), so the getter itself is accessed through the original pointer on platforms that hand out tagged pointers.
	using namespace UE::MovieScene::Private;
	static_assert((NumericVariantCustomPtrTopByteTagged & CUSTOMPTR_FlagBits) == NumericVariantCustomPtrTopByteTagged && (NumericVariantCustomPtrTopByteTagged & CUSTOMPTR_Weak) == 0, "Top-byte tag flag must be a free bit in CUSTOMPTR_FlagBits");

	const uint64 OriginalValue = reinterpret_cast<const uint64>(InDynamicValue);
	const uint64 NewValue      = OriginalValue & ~NumericVariantTopByteBits;
	checkf((NewValue & ~PAYLOAD_Bits) == 0, TEXT("Unable to store a pointer outside of a 48 bit address space in this container"));

	UMovieSceneNumericVariantGetter* AccessPtr = bNumericVariantAccessThroughTaggedPointer ? InDynamicValue : reinterpret_cast<UMovieSceneNumericVariantGetter*>(NewValue);
	if (AccessPtr)
	{
		AccessPtr->ReferenceToSelf = InDynamicValue;
	}

	const uint64 TopByteTaggedFlag = (NewValue != OriginalValue) ? NumericVariantCustomPtrTopByteTagged : 0ull;
	*reinterpret_cast<uint64*>(Data) = NewValue | TAGGED_Bits | TYPE_CustomPtr | TopByteTaggedFlag;
}

void FMovieSceneNumericVariant::SetWeakUnsafe(UMovieSceneNumericVariantGetter* InDynamicValue)
{
	Set(InDynamicValue);
	MakeWeakUnsafe();
}


void FMovieSceneNumericVariant::MakeWeakUnsafe()
{
	// Already weak: the getter may have been destroyed, so its stale address must not be used to rebuild WeakCustomGetter
	if (IsCustomPtr() && !HasCustomWeakPtrFlag())
	{
#if UE_MOVIESCENE_WEAKNUMERICVARIANT_CHECKS
		// Building the weak pointer reads the getter, so it must use the original pointer on platforms that hand out tagged pointers, and the untagged address elsewhere
		using namespace UE::MovieScene::Private;
		const uint64 PtrValue = (*reinterpret_cast<const uint64*>(Data) & PAYLOAD_Bits) & ~CUSTOMPTR_FlagBits;
		UMovieSceneNumericVariantGetter* UntaggedPtr = reinterpret_cast<UMovieSceneNumericVariantGetter*>(PtrValue);

		const bool bTopByteTagged = (*reinterpret_cast<const uint64*>(Data) & NumericVariantCustomPtrTopByteTagged) != 0ull;
		WeakCustomGetter = (bNumericVariantAccessThroughTaggedPointer && bTopByteTagged && UntaggedPtr) ? ReadOriginalGetterPointer(UntaggedPtr) : UntaggedPtr;
#endif
		*reinterpret_cast<uint64*>(Data) |= CUSTOMPTR_Weak;
	}
}

double FMovieSceneNumericVariant::Get() const
{
	if (IsLiteral())
	{
		return GetLiteral();
	}

	if (IsCustomPtr())
	{
		UMovieSceneNumericVariantGetter* Getter = GetCustomPtr();
		if (Getter)
		{
			return Getter->GetValue();
		}
	}

	return 0.0;
}

void FMovieSceneNumericVariant::SetTypeBits(uint8 InType)
{
	check(!IsLiteral() && (InType & 0x7) == InType); // Must fit into the type mask

	const uint64 TypeMask = uint64(InType & 0x7) << 48;
	*reinterpret_cast<uint64*>(Data) |= (TypeMask & TYPE_Bits);

#if UE_MOVIESCENE_WEAKNUMERICVARIANT_CHECKS
	WeakCustomGetter = nullptr;
#endif
}

uint8 FMovieSceneNumericVariant::GetTypeBits() const
{
	check(!IsLiteral());

	const uint64 Type = (*reinterpret_cast<const uint64*>(Data)) & TYPE_Bits;
	return uint8(Type >> 48);
}

bool FMovieSceneNumericVariant::HasCustomWeakPtrFlag() const
{
	check(!IsLiteral() && (GetTypeBits() == TYPE_CustomPtr));
	return (*reinterpret_cast<const uint64*>(Data) & CUSTOMPTR_Weak) != 0ull;
}

UMovieSceneNumericVariantGetter* FMovieSceneNumericVariant::GetCustomPtr() const
{
	check(IsCustomPtr());

	const uint64 PtrValue = (*reinterpret_cast<const uint64*>(Data) & PAYLOAD_Bits) & ~CUSTOMPTR_FlagBits;

	UMovieSceneNumericVariantGetter* Ptr = reinterpret_cast<UMovieSceneNumericVariantGetter*>(PtrValue);

#if UE_MOVIESCENE_WEAKNUMERICVARIANT_CHECKS
	if (Ptr && HasCustomWeakPtrFlag() && !ensureMsgf(WeakCustomGetter.Get() != nullptr, TEXT("Weakly referenced getter stored in FMovieSceneNumericVariant has been destroyed!")))
	{
		return nullptr;
	}
#endif

	// Return the exact pointer we were assigned so that it compares equal to other references to the same object
	if (Ptr && (*reinterpret_cast<const uint64*>(Data) & UE::MovieScene::Private::NumericVariantCustomPtrTopByteTagged) != 0ull)
	{
		return UE::MovieScene::Private::ReadOriginalGetterPointer(Ptr);
	}

	return Ptr;
}

bool FMovieSceneNumericVariant::Serialize(FArchive& Ar)
{
	if (Ar.IsLoading())
	{
		SerializeCustom(Ar, [this](FArchive& Ar, uint8& TypeBits, void* InOutData){

			uint8 Type = 0;
			Ar << Type;

			if (Type == 0)
			{
				UMovieSceneNumericVariantGetter* Getter = nullptr;
				Ar << Getter;

				Set(Getter);
			}
			else
			{
				uint8 Payload[6];
				Ar.Serialize(Payload, sizeof(Payload));
				FMemory::Memcpy(InOutData, Payload, sizeof(Payload));
				TypeBits = Type;
			}
		});
	}
	else
	{
		SerializeCustom(Ar, [this](FArchive& Ar, uint8& TypeBits, void* InOutData){
			uint8 Type = GetTypeBits();

			if (Ar.GetArchiveState().IsSaving())
			{
				Ar << Type;
			}

			if (Type == 0)
			{
				UMovieSceneNumericVariantGetter* Getter = GetCustomPtr();
				Ar << Getter;
			}
			else
			{
				uint8 Payload[6];
				FMemory::Memcpy(Payload, InOutData, sizeof(Payload));
				Ar.Serialize(Payload, sizeof(Payload));
			}
		});
	}

	return true;
}

bool FMovieSceneNumericVariant::SerializeCustom(FArchive& Ar, TFunctionRef<void(FArchive&, uint8&, void*)> InCustomSerializer)
{
	if (Ar.IsLoading())
	{
		bool bIsLiteral = true;
		Ar << bIsLiteral;

		if (bIsLiteral)
		{
			// This variant may currently hold a custom getter (for example, when undo loads over a live object), so assign through Set rather than GetLiteralRef
			double LiteralValue = 0.0;
			Ar << LiteralValue;
			Set(LiteralValue);
		}
		else
		{
			// First off, initialize this type to be a custom type specified by the tagged bits
			uint64* Value = reinterpret_cast<uint64*>(Data);
			*Value = TAGGED_Bits;

			// Pass the type bits through to the serializer
			uint8 TypeBits = 0;
			InCustomSerializer(Ar, TypeBits, Data);

			// Assign type bits
			SetTypeBits(TypeBits);
		}
	}
	else
	{
		bool bIsLiteral = IsLiteral();

		if (Ar.GetArchiveState().IsSaving())
		{
			Ar << bIsLiteral;
		}

		if (bIsLiteral)
		{
			Ar << GetLiteralRef();
		}
		else
		{
			uint8 TypeBits = GetTypeBits();
			InCustomSerializer(Ar, TypeBits, Data);
		}
	}
	return true;
}

bool FMovieSceneNumericVariant::SerializeFromMismatchedTag(const FPropertyTag& Tag, FStructuredArchive::FSlot Slot)
{
	if (Tag.Type == NAME_DoubleProperty)
	{
		double Value = 0.0;
		Slot << Value;
		Set(Value);
		return true;
	}
	if (Tag.Type == NAME_FloatProperty)
	{
		float Value = 0.f;
		Slot << Value;
		Set(Value);
		return true;
	}

	// int64 and uint64 are not supported in this variant without loss of precision

	if (Tag.Type == NAME_ByteProperty)
	{
		int32 Value = 0;
		Slot << Value;
		Set(Value);
		return true;
	}
	if (Tag.Type == NAME_Int32Property || Tag.Type == NAME_IntProperty)
	{
		int32 Value = 0;
		Slot << Value;
		Set(Value);
		return true;
	}
	if (Tag.Type == NAME_Int16Property)
	{
		int16 Value = 0;
		Slot << Value;
		Set(Value);
		return true;
	}
	if (Tag.Type == NAME_Int8Property)
	{
		int8 Value = 0;
		Slot << Value;
		Set(Value);
		return true;
	}

	if (Tag.Type == NAME_UInt32Property)
	{
		uint32 Value = 0;
		Slot << Value;
		Set(Value);
		return true;
	}
	if (Tag.Type == NAME_UInt16Property)
	{
		uint16 Value = 0;
		Slot << Value;
		Set(Value);
		return true;
	}
	if (Tag.Type == NAME_ByteProperty)
	{
		uint8 Value = 0;
		Slot << Value;
		Set(Value);
		return true;
	}

	return false;
}

bool FMovieSceneNumericVariant::Identical(const FMovieSceneNumericVariant* Other, uint32 PortFlags) const
{
	return *this == *Other;
}

void FMovieSceneNumericVariant::AddStructReferencedObjects(FReferenceCollector& Collector)
{
	if (!IsLiteral() && GetTypeBits() == TYPE_CustomPtr)
	{
		// Check the weak flag first: GetCustomPtr dereferences tagged getters, which may already be destroyed when weakly referenced
		const bool bReportReference = !HasCustomWeakPtrFlag();
		UMovieSceneNumericVariantGetter* Getter = bReportReference ? GetCustomPtr() : nullptr;
		if (Getter)
		{
			const FProperty* Property = Collector.GetSerializedProperty();
			Collector.AddReferencedObject(Getter->ReferenceToSelf, nullptr, Property);
		}
	}
}

bool FMovieSceneNumericVariant::ExportTextItem(FString& ValueStr, const FMovieSceneNumericVariant& DefaultValue, UObject* Parent, int32 PortFlags, UObject* ExportRootScope) const
{
	return false;
}

bool FMovieSceneNumericVariant::ImportTextItem(const TCHAR*& Buffer, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText, FArchive* InSerializingArchive)
{
	return false;
}

void FMovieSceneNumericVariant::GetPreloadDependencies(TArray<UObject*>& OutDeps)
{
	
}
