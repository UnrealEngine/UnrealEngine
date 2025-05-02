// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/StringFwd.h"
#include "Internationalization/Text.h"
#include "Misc/ScopeExit.h"

#define UE_API CORE_API

class FCbFieldViewIterator;
class FCbWriter;
template <typename FuncType> class TFunctionRef;

namespace UE { class FLogTemplate; }
namespace UE { struct FLogTemplateOptions; }
namespace UE::Logging::Private { struct FLogField; }

namespace UE::Logging::Private
{

/** Store a log template in an allocation from FMemory. */
class FMemoryLogTemplateStorage
{
public:
	FMemoryLogTemplateStorage() = default;
	FMemoryLogTemplateStorage(const FMemoryLogTemplateStorage&) = delete;
	FMemoryLogTemplateStorage& operator=(const FMemoryLogTemplateStorage&) = delete;

	~FMemoryLogTemplateStorage()
	{
		FMemory::Free(Data);
	}

	inline void* Allocate(int32 Size)
	{
		Data = FMemory::Malloc(Size);
		return Data;
	}

	inline const void* Get() const
	{
		return Data;
	}

	inline void* Detach()
	{
		ON_SCOPE_EXIT { Data = nullptr; };
		return Data;
	}

private:
	void* Data = nullptr;
};

UE_API void CreateLogTemplate(const TCHAR* Format, const FLogTemplateOptions& Options, const FLogField* Fields, int32 FieldCount, TFunctionRef<void* (int32)> Allocate);
UE_API void CreateLocalizedLogTemplate(const FText& Format, const FLogTemplateOptions& Options, const FLogField* Fields, int32 FieldCount, TFunctionRef<void* (int32)> Allocate);
UE_API void CreateLocalizedLogTemplate(const TCHAR* TextNamespace, const TCHAR* TextKey, const TCHAR* Format, const FLogTemplateOptions& Options, const FLogField* Fields, int32 FieldCount, TFunctionRef<void* (int32)> Allocate);

UE_API void DestroyLogTemplate(FLogTemplate* Template);

} // UE::Logging::Private

namespace UE
{

/** Options to control how log templates are parsed and perform formatting. */
struct FLogTemplateOptions
{
	/** If true, allow field references of the form A.B.C to access fields of objects within objects. */
	bool bAllowSubObjectReferences = false;
};

UE_API void FormatLogTo(FUtf8StringBuilderBase& Out, const FLogTemplate* Template, const FCbFieldViewIterator& Fields);
UE_API void FormatLogTo(FWideStringBuilderBase& Out, const FLogTemplate* Template, const FCbFieldViewIterator& Fields);
UE_API FText FormatLogToText(const FLogTemplate* Template, const FCbFieldViewIterator& Fields);

/** A log template that is templated on its storage. */
template <typename StorageType>
class TLogTemplate
{
public:
	inline explicit TLogTemplate(const TCHAR* Format, const FLogTemplateOptions& Options = {}, const Logging::Private::FLogField* Fields = nullptr, int32 FieldCount = 0)
	{
		Logging::Private::CreateLogTemplate(Format, Options, Fields, FieldCount, [this](int32 Size) { return Storage.Allocate(Size); });
	}

	inline explicit TLogTemplate(const FText& Format, const FLogTemplateOptions& Options = {}, const Logging::Private::FLogField* Fields = nullptr, int32 FieldCount = 0)
	{
		Logging::Private::CreateLocalizedLogTemplate(Format, Options, Fields, FieldCount, [this](int32 Size) { return Storage.Allocate(Size); });
	}

	inline explicit TLogTemplate(const TCHAR* TextNamespace, const TCHAR* TextKey, const TCHAR* Format, const FLogTemplateOptions& Options = {}, const Logging::Private::FLogField* Fields = nullptr, int32 FieldCount = 0)
	{
		Logging::Private::CreateLocalizedLogTemplate(TextNamespace, TextKey, Format, Options, Fields, FieldCount, [this](int32 Size) { return Storage.Allocate(Size); });
	}

	inline void FormatTo(FUtf8StringBuilderBase& Out, const FCbFieldViewIterator& Fields)
	{
		FormatLogTo(Out, Get(), Fields);
	}

	inline void FormatTo(FWideStringBuilderBase& Out, const FCbFieldViewIterator& Fields)
	{
		FormatLogTo(Out, Get(), Fields);
	}

	inline FText FormatToText(const FCbFieldViewIterator& Fields)
	{
		return FormatLogToText(Get(), Fields);
	}

	inline ~TLogTemplate()
	{
		Logging::Private::DestroyLogTemplate(Get());
	}

	inline FLogTemplate* Get() const
	{
		return (FLogTemplate*)Storage.Get();
	}

	inline FLogTemplate* Detach()
		requires requires (StorageType& S) { S.Detach(); }
	{
		return (FLogTemplate*)Storage.Detach();
	}

private:
	TLogTemplate() = default;

	StorageType Storage;
};

/** Create a log template on the heap. */
inline FLogTemplate* CreateLogTemplate(const TCHAR* Format, const FLogTemplateOptions& Options = {})
{
	return TLogTemplate<Logging::Private::FMemoryLogTemplateStorage>(Format, Options).Detach();
}

/** Create a localized log template on the heap. */
inline FLogTemplate* CreateLogTemplate(const FText& Format, const FLogTemplateOptions& Options = {})
{
	return TLogTemplate<Logging::Private::FMemoryLogTemplateStorage>(Format, Options).Detach();
}

/** Create a localized log template on the heap. */
inline FLogTemplate* CreateLogTemplate(const TCHAR* TextNamespace, const TCHAR* TextKey, const TCHAR* Format, const FLogTemplateOptions& Options = {})
{
	return TLogTemplate<Logging::Private::FMemoryLogTemplateStorage>(TextNamespace, TextKey, Format, Options).Detach();
}

/** Destroy a log template allocated by CreateLogTemplate. */
inline void DestroyLogTemplate(FLogTemplate* Template)
{
	Logging::Private::DestroyLogTemplate(Template);
	FMemory::Free(Template);
}

/**
 * Serializes a localized log format template to compact binary. Call from SerializeForLog.
 *
 * @param Writer   A writer to serialize $locformat, $locns, $lockey fields to.
 * @param Format   A localized format template to serialize into the writer. Must have a namespace and key!
 */
UE_API void SerializeLogFormat(FCbWriter& Writer, const FText& Format);

} // UE

#undef UE_API
