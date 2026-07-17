// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/AnsiString.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "VerseContentScope.h"
#include "VerseFunction.h"
#include "VerseString.h"
#include "VerseValue.h"

#if WITH_ENGINE
#include "UnrealEngine.h"
#else
#include "VersePredictsTesting.h"
#endif

#define PREDICTS_DIE(Message) checkf(false, TEXT("%s"), TEXT(Message))

struct FVersePredictsNode
{
	static inline constexpr int32 InvalidID{-1};
	static inline constexpr int32 ServerID{0};

	static FVersePredictsNode Server() { return FVersePredictsNode{ServerID}; }

	int32 Value{InvalidID};

	FVersePredictsNode() = default;
	FVersePredictsNode(bool) = delete;

	explicit FVersePredictsNode(int32 InValue) : Value{InValue} {}
	operator int32() const { return Value; }

	bool operator==(const FVersePredictsNode&) const = default;
	bool IsValid() const { return Value >= 0; }
	bool IsServer() const { return FVersePredictsNode::IsServer(Value); }
	bool IsClient() const { return IsValid() && !IsServer(); }
	static bool IsServer(int32 Value) { return Value == ServerID; }
};
inline uint32 GetTypeHash(const FVersePredictsNode Node)
{
	const auto& [A] = Node;
	return GetTypeHash(A);
}

struct FVersePredictsTimer
{
	FTimerHandle Handle;
	TWeakObjectPtr<class UWorld> World;
	FVersePredictsNode Node;
	bool IsValid() const
	{
#if WITH_ENGINE
		return Handle.IsValid() && World.IsValid();
#else
		return Handle.IsValid();
#endif
	}
	void Reset()
	{
		Handle = FTimerHandle{};
		World.Reset();
	}
	bool operator==(const FVersePredictsTimer&) const = default;
};
inline uint32 GetTypeHash(const FVersePredictsTimer& Timer)
{
	const auto& [A, B, C] = Timer;
	return HashCombine(GetTypeHash(A), GetTypeHash(B), GetTypeHash(C));
}

enum class EPredictsKind : uint8
{
	String		 = 0,
	Class		 = 1,
	ObjectHeader = 2,
	Object		 = 3,
	VObjectStub	 = 4,
	Function	 = 5,
	_Num
};

struct FVersePredictsID
{
	FVersePredictsID() = default;
	uint64 Value{0};

	//   [63:24] Generation (40 bits — bumped on seq reuse)
	//   [23:4]  Sequence   (20 bits — index into per-kind arrays, 0 = invalid)
	//   [3]     DeadBit    (1 bit — set when transmitting a tombstone)
	//   [2:0]   Kind       (3 bits — EPredictsKind)
	static constexpr int32 NumKinds = int32(EPredictsKind::_Num);

	static constexpr uint64 KindBits = 3;
	static constexpr uint64 KindMask = (uint64{1} << KindBits) - 1;
	static constexpr uint64 DeadBit  = uint64{1} << KindBits;
	static constexpr uint64 SeqShift = KindBits + 1;
	static constexpr uint64 SeqBits  = 20;
	static constexpr uint64 SeqMask  = (uint64{1} << SeqBits) - 1;
	static constexpr uint64 GenShift  = SeqShift + SeqBits;

	explicit FVersePredictsID(int64 InValue) : FVersePredictsID{uint64(InValue)} {}
	explicit FVersePredictsID(uint64 InValue) : Value{InValue} {}
	FVersePredictsID(EPredictsKind Kind, uint32 Seq, uint64 Gen)
		: Value{(Gen << GenShift) | (uint64{Seq} << SeqShift) | static_cast<uint64>(Kind)}
	{
	}

	EPredictsKind Kind() const { return static_cast<EPredictsKind>(Value & KindMask); }
	uint32 Seq() const { return static_cast<uint32>((Value >> SeqShift) & SeqMask); }
	uint64 Gen() const { return Value >> GenShift; }
	bool IsDead() const { return (Value & DeadBit) != 0; }
	FVersePredictsID AsDead() const { return FVersePredictsID{Value | DeadBit}; }
	FVersePredictsID ClearDead() const { return FVersePredictsID{Value & ~DeadBit}; }
	bool IsValid() const { return Seq() != 0; }
	bool operator==(const FVersePredictsID&) const = default;
};
static_assert(sizeof(FVersePredictsID) == sizeof(int64));
inline uint32 GetTypeHash(const FVersePredictsID ID)
{
	return GetTypeHash(ID.Value);
}

inline FVersePredictsID ObjectCellIDFrom(FVersePredictsID HeaderCellID)
{
	checkf(HeaderCellID.Kind() == EPredictsKind::ObjectHeader, TEXT("expected ObjectHeader, got %d"),
		static_cast<int32>(HeaderCellID.Kind()));
	return FVersePredictsID{EPredictsKind::Object, HeaderCellID.Seq(), HeaderCellID.Gen()};
}

inline FVersePredictsID HeaderCellIDFrom(FVersePredictsID ObjectCellID)
{
	checkf(ObjectCellID.Kind() == EPredictsKind::Object, TEXT("expected Object, got %d"),
		EnumToUnderlyingType(ObjectCellID.Kind()));
	return FVersePredictsID{EPredictsKind::ObjectHeader, ObjectCellID.Seq(), ObjectCellID.Gen()};
}

union FPredictsCell
{
	struct FObjectHeader
	{
		uint32 ManagedContext{0};
		FVersePredictsID ClassCellID;
		TArray<uint8>* ManagedID{nullptr};
	};

	struct FObject
	{
		TWeakObjectPtr<UObject> Obj;
	};

	struct FFunc
	{
		FVersePredictsID Context;
		FVersePredictsID SelfID;
		FVersePredictsID FuncNameStringID;
	};

	struct FClass
	{
		TWeakObjectPtr<UClass> Ptr;
		FVersePredictsID PathStringID;
	};

	FPredictsCell() : String{nullptr} {}
	explicit FPredictsCell(FObjectHeader InObjectHeader) : ObjectHeader{InObjectHeader} {}
	explicit FPredictsCell(FObject InObject) : Object{InObject} {}
	explicit FPredictsCell(FFunc InFunc) : Func{InFunc} {}
	explicit FPredictsCell(FAnsiString* InString) : String{InString} {}
	explicit FPredictsCell(FClass InClass) : Class{InClass} {}
	~FPredictsCell() = default;
	FPredictsCell(const FPredictsCell&) = default;
	FPredictsCell(FPredictsCell&&) = default;
	FPredictsCell& operator=(const FPredictsCell&) = default;
	FPredictsCell& operator=(FPredictsCell&&) = default;

	static void CheckCompiletimeInvariants()
	{
		static_assert(std::is_trivially_copyable_v<FPredictsCell>);
		static_assert(std::is_trivially_destructible_v<FPredictsCell>);
	}

	FObjectHeader		ObjectHeader;
	FObject				Object;
	FFunc				Func;
	FAnsiString*		String;
	FClass				Class;
};

using FVersePredictsVarKeys = TMap<FVersePredictsID, TSet<FAnsiString>>;

struct FVersePredictsManagedObjectServer
{
	UObject* const WorldContext{nullptr};
	UNetConnection* const Connection{nullptr};
	FVersePredictsNode ClientNode;

	FMemoryWriter ManagedID;
};

struct FVersePredictsManagedObjectClient
{
	UObject* const WorldContext{nullptr};
	UNetConnection* const Connection{nullptr};
	FVersePredictsNode Node;

	FMemoryReader ManagedID;
};

struct FIrisRelevancyInfo
{
	enum class EStatus : uint8
	{
		AlwaysRelevant,   // relevant for all clients, no tracking
		NeverRelevant,    // never relevant for any client
		Pending,          // unknown yet, re-query next pass
		Tracked,          // Iris-backed, participates in relevancy tracking
	};
	EStatus Status;
};

struct FVersePredictsManagedObjectHandler
{
	// This struct provides an interop layer between <predicts> and existing native frameworks that
	// manage their own UObject replication.
	//
	// On the server:
	//
	//	 Implement `ServerClaimObject` to take ownership of a UObject, and optionally
	//	 `ServerGetObjectID` to serialize a network-representation of your object ID to be consumed
	//	 by `ClientSetObjectID` or `ClientFindObjectWithID` as appropriate.
	//
	// On the client:
	//	 Frameworks can interop with <predicts> replication in one of two ways:
	//		 a) Fully control UObject lookup/creation by implementing `ClientFindObjectWithID`
	//			(return `nullptr` if the object isn’t found or invalid), or
	//		 b) Let <predicts> create the UObject for you; implement `ClientSetObjectID` to link the
	//			replicated data in `FVersePredictsManagedObjectClient::ManagedID` to your object's
	//			clientside state.
	//
	// Frameworks can optionally define `ClientIsObjectValid` to handle cases where objects might
	// become invalid for framework-specific reasons. This check is only supported for handlers that
	// implement `ClientFindObjectWithID`.
	//
	// Register handlers via `IVersePredictsModule::WithManagedObjectHandler`.

	TFunction<bool(UObject*)> ServerClaimObject;
	TFunction<void(UObject*, FVersePredictsManagedObjectServer&)> ServerGetObjectID;
	TFunction<FIrisRelevancyInfo(UObject*)> ServerGetIrisRelevancyInfo;
	TFunction<void(UObject*, FVersePredictsManagedObjectClient&)> ClientSetObjectID;
	TFunction<UObject*(FVersePredictsManagedObjectClient&)> ClientFindObjectWithID;
	TFunction<bool(const UObject*, FVersePredictsManagedObjectClient&)> ClientIsObjectValid;

	bool IsValid() const
	{
		if (!ServerClaimObject)
		{
			return false;
		}
		// At least one of the client-side resolvers must be set. Both may be set together:
		// `ClientFindObjectWithID` returns the framework-owned UObject at load time, and
		// `ClientSetObjectID` fires as a post-replication thunk once Predicts has bound an ID to
		// that UObject on the client.
		if (!ClientFindObjectWithID && !ClientSetObjectID)
		{
			return false;
		}
		// `ClientIsObjectValid` only makes sense for framework-owned objects (FindObjectWithID).
		if (ClientIsObjectValid && !ClientFindObjectWithID)
		{
			return false;
		}

		return true;
	}

	FString Name;
};


class FVersePredictsFunction
{
public:
	FVersePredictsFunction() = default;
	explicit FVersePredictsFunction(const TSharedPtr<verse::FContentScope>& Scope, const FVerseFunction& Func);

	template <typename... ArgTypes>
	void Invoke(ArgTypes&&... Args)
	{
#if WITH_VERSE_BPVM
		if (!(ensure(Scope) && ensure(Func.IsValid())))
		{
			return;
		}

		verse::FContentScopeGuard ContentScopeGuard{Scope.ToSharedRef()};
		TVerseFunction<void(ArgTypes...)> F{Func};
		F(verse::FExecutionContext::GetActiveContext(), ::Forward<ArgTypes>(Args)...);
#else
		PREDICTS_DIE("FVersePredictsFunction is not implemented on VerseVM clients.");
#endif
	}

private:
	TSharedPtr<verse::FContentScope> Scope;
	FVerseFunction Func{EDefaultConstructVerseFunction::UnsafeDoNotUse};
};

/// Delivered to consumers of `ClientAddPredictsFuncRegistrationListener` when a new
/// `<predicts>` function cell arrives on the client for a subscribed context object.
struct FPredictsFuncRegistration
{
	FVersePredictsID FuncCellID;
	UObject* SelfObject;
};

DECLARE_DELEGATE_OneParam(FClientOnPredictsFuncRegistered, const FPredictsFuncRegistration&);
