// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NessBindCpp.h"
#include "Misc/Optional.h"

#define UE_API NESSCORE_API
namespace Ness
{

// Either enum/struct bind function pointer or its return value once bound
class FIdOrFunc
{
public:
	using BindEnumFn = FEnumId (*)();
	using BindStructFn = FBindId (*)(FUnloadableStruct* This);

	FIdOrFunc() = default;
	FIdOrFunc(FInnerId Id) : Handle(IdBit | Id.Idx) {}
	FIdOrFunc(BindEnumFn Fn) : Handle(reinterpret_cast<uint64>(Fn))		{ checkSlow(AsEnumFunc() == Fn); }
	FIdOrFunc(BindStructFn Fn) : Handle(reinterpret_cast<uint64>(Fn))	{ checkSlow(AsStructFunc() == Fn); }

	bool						IsId() const			{ return !!(Handle & IdBit); }
	FInnerId					AsId() const			{ checkSlow(IsId()); return FInnerId{ static_cast<uint32>(Handle) }; }
	BindEnumFn					AsEnumFunc() const		{ checkSlow(!IsId()); return reinterpret_cast<BindEnumFn>(Handle); }
	BindStructFn				AsStructFunc() const	{ checkSlow(!IsId()); return reinterpret_cast<BindStructFn>(Handle); }

private:
	static constexpr uint64		IdBit = uint64(1) << FPlatformMemory::KernelAddressBit; // Never set in a function pointer
	uint64						Handle = 0;
};

// Single-linked list, assumes enums are bound before being unloaded or never bound
struct FUnloadableEnum
{
	FIdOrFunc					Bind;
	FUnloadableEnum*			Next;
};

// Single-linked list, assumes structs are bound before being unloaded or never bound
struct FUnloadableStruct
{
	FIdOrFunc					Bind;
	FUnloadableStruct*			Next;
};

// For enums whose code is never unloaded, e.g. in monolithic builds
struct FResidentEnum
{
	using Func = FEnumId (*)();
	Func						Bind;
	FResidentEnum*				Next;
};

// For structs whose code is never unloaded, e.g. in monolithic builds
struct FResidentStruct
{
	using Func = FBindId (*)(FResidentStruct* This);
	Func						Bind;
	FResidentStruct*			Next;
};

// Bind all enums and structs that registered themselves since the last call
//
// Consumes the lists, i.e. leaves them and the links of their nodes null, and then binds resident enums,
// unloadable enums, resident structs and unloadable structs, each list in registration order.
// Call when static init is over, e.g. after loading a module.
//
// @return Number of bound enums and structs
UE_API uint32 DrainAndBind(FStaticRegistrations& Registrations);

// Links itself into one of the Runtime::GetStaticRegistrations() lists when constructed during static init
template<typename T, T* FStaticRegistrations::* HeadPtr, class Runtime>
struct TAutoLinked : T
{
	TAutoLinked(decltype(T::Bind) Bind)
	: T{Bind, Runtime::GetStaticRegistrations().*HeadPtr}
	{
		Runtime::GetStaticRegistrations().*HeadPtr = this;
	}

	// Call when destroyed before DrainAndBind() consumed the list
	void Unlink()
	{
		for (T** It = &(Runtime::GetStaticRegistrations().*HeadPtr); *It; It = &(*It)->Next)
		{
			if (*It == this)
			{
				*It = this->Next;
				break;
			}
		}
	}

	TAutoLinked(const TAutoLinked&) = delete;
	TAutoLinked& operator=(const TAutoLinked&) = delete;
};

// Declares an enum that stays declared until shutdown, e.g. in monolithic builds
//
// @param Declare	Indexes and declares the enum and returns its id
template<class Runtime>
struct TResidentEnumRegistration
: TAutoLinked<FResidentEnum, &FStaticRegistrations::ResidentEnums, Runtime>
{
	using Super = TAutoLinked<FResidentEnum, &FStaticRegistrations::ResidentEnums, Runtime>;

	explicit TResidentEnumRegistration(FResidentEnum::Func Declare) : Super(Declare) {}
};

// Declares an enum and drops it again when destroyed, e.g. when its module is unloaded
//
// @param Declare	Indexes and declares the enum and returns its id
template<class Runtime>
struct TUnloadableEnumRegistration
: TAutoLinked<FUnloadableEnum, &FStaticRegistrations::UnloadableEnums, Runtime>
{
	using Super = TAutoLinked<FUnloadableEnum, &FStaticRegistrations::UnloadableEnums, Runtime>;

	explicit TUnloadableEnumRegistration(FIdOrFunc::BindEnumFn Declare)
	: Super(FIdOrFunc(Declare))
	{}

	~TUnloadableEnumRegistration()
	{
		if (this->Bind.IsId())
		{
			Runtime::GetEnums().Drop(this->Bind.AsId().AsEnum());
		}
		else
		{
			this->Unlink();
		}
	}
};

// Registers a custom binding that stays bound until shutdown, e.g. in monolithic builds
//
// Static init only links the registration, the binding is constructed, declared and bound by BindFn
//
// @param BindFn	Captureless FBindId(TOptional<Binding>&) function or lambda that constructs, declares and
//					binds the binding and returns its id, e.g. &BindMemberwise<Binding, Runtime, true>
template<class Binding, class Runtime, auto BindFn>
struct TResidentStructRegistration
: TOptional<Binding>
, TAutoLinked<FResidentStruct, &FStaticRegistrations::ResidentStructs, Runtime>
{
	using Super = TAutoLinked<FResidentStruct, &FStaticRegistrations::ResidentStructs, Runtime>;

	TResidentStructRegistration() : Super(&BindThis) {}

	static FBindId BindThis(FResidentStruct* This)
	{
		return BindFn(static_cast<TResidentStructRegistration&>(*This));
	}
};

// Like TResidentStructRegistration, but drops the binding again when destroyed, e.g. when its module is unloaded
//
// @param bBindDefault	Whether BindFn also binds a default instance that must be dropped
template<class Binding, class Runtime, auto BindFn, bool bBindDefault>
struct TUnloadableStructRegistration
: TOptional<Binding>
, TAutoLinked<FUnloadableStruct, &FStaticRegistrations::UnloadableStructs, Runtime>
{
	using Super = TAutoLinked<FUnloadableStruct, &FStaticRegistrations::UnloadableStructs, Runtime>;

	TUnloadableStructRegistration()
	: Super(FIdOrFunc(&BindThis))
	{}

	~TUnloadableStructRegistration()
	{
		if (this->Bind.IsId())
		{
			const FBindId Id = this->Bind.AsId().AsStructBindId();
			if constexpr (bBindDefault)
			{
				Runtime::EditDefaults()->Drop(Id);
			}
			Runtime::GetCustoms().DropStruct(Id);
		}
		else
		{
			this->Unlink();
		}
	}

	static FBindId BindThis(FUnloadableStruct* This)
	{
		return BindFn(static_cast<TUnloadableStructRegistration&>(*This));
	}
};

} // namespace Ness
#undef UE_API