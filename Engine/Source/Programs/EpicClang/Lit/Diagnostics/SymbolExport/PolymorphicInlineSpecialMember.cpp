// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// An inline body normally makes an export redundant, but not for a constructor or
// destructor of a class that has a vptr. Such a body stores the class's vptrs, so
// a consumer that inlines it needs the class's vftable, and a class exported per
// member never exports one. The annotation is what stops the body being inlined
// into the consumer, so it is load-bearing.
//
// Measured with MSVC 19.51 on a class with three vptrs (one primary base, two
// interface bases): with the annotation the consumer calls the imported
// constructor and references no vftable; without it the consumer is left with
// three unresolved vftable references, one per vptr. This is the shape of
// FortniteGame's UFortItemDefinition, whose seven vptrs produced seven unresolved
// externals when the annotation was removed.

// RUN: clang++ --target=x86_64-pc-windows-msvc -fms-extensions -fsyntax-only -Wunreal-engine-symbol-export -Xclang -verify %s
// RUN: clang++ --target=x86_64-unknown-linux-gnu -fsyntax-only -Wunreal-engine-symbol-export -Xclang -verify %s

#if defined(_WIN32)
#define MODULE_API __declspec(dllexport)
#else
#define MODULE_API __attribute__((visibility("default")))
#endif

class UBase
{
public:
	virtual ~UBase() {}
	virtual void KeyVirtual();
};

class IInterface
{
public:
	virtual void Required() = 0;
};

// Polymorphic, exported per member. The special members keep their annotation.
class UDerived : public UBase, public IInterface
{
public:
	MODULE_API UDerived();

	// Inline delegating constructor: not flagged.
	MODULE_API UDerived(const int& Init) : UDerived() {}

	// Inline destructor: not flagged, for the same reason.
	MODULE_API ~UDerived() {}

	void Required() override {}

	// A non-special inline member stores no vptr and references no vftable, so
	// its export really is redundant and is still flagged.
	// expected-warning@+1 {{inline functions do not require an export annotation}}
	MODULE_API void Helper() {}
};

// Declared inline in the class with the body further down the same file. The vptr
// stores are in that body wherever it is written, so these keep their annotation
// too: the deferred path that decides where a body lives must not reach them.
class USplitBody : public UBase
{
public:
	MODULE_API inline USplitBody();
	MODULE_API inline ~USplitBody();

	// Not a special member, so the deferred path does apply, and a body the file
	// carries makes the export redundant.
	// expected-warning@+1 {{inline functions do not require an export annotation}}
	MODULE_API inline void SplitHelper();
};

inline USplitBody::USplitBody() {}
inline USplitBody::~USplitBody() {}
inline void USplitBody::SplitHelper() {}

// A defaulted special member of a polymorphic class stores vptrs too.
class UDefaulted : public UBase
{
public:
	MODULE_API UDefaulted() = default;
	MODULE_API ~UDefaulted() {}
};

// Virtual inheritance puts a vbptr in the object, so the same applies.
class FVirtualBase : public virtual UBase
{
public:
	MODULE_API FVirtualBase(int) {}
};

// No vptr anywhere: an inline constructor needs no vftable, so the export is
// redundant and is still flagged.
class FPlain
{
public:
	// expected-warning@+1 {{inline functions do not require an export annotation}}
	MODULE_API FPlain(int) {}

	// expected-warning@+1 {{inline functions do not require an export annotation}}
	MODULE_API ~FPlain() {}
};

// A polymorphic class template instantiates its own vftable as a COMDAT in every
// consumer, so nothing has to be imported and the export stays redundant.
template <typename T>
class TPolymorphic : public UBase
{
public:
	// expected-warning@+1 {{template functions do not require an export annotation}}
	MODULE_API TPolymorphic(T) {}
};
