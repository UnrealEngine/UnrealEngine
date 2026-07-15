// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/StringView.h"
#include "NessTypes.h"

#define UE_API NESSCORE_API

namespace UE::Ness
{

template<typename T> TOptional<T> Parse(FUtf8StringView String)
{
	static_assert(!sizeof(T), "Unsupported type for Parse");
}

template<> UE_API TOptional<ESizeType>			Parse(FUtf8StringView String);
template<> UE_API TOptional<ELeafWidth>			Parse(FUtf8StringView String);

template<> UE_API TOptional<FUnpackedLeafType>	Parse(FUtf8StringView String);

template<> UE_API TOptional<bool>				Parse(FUtf8StringView String);
template<> UE_API TOptional<int8> 				Parse(FUtf8StringView String);
template<> UE_API TOptional<int16>				Parse(FUtf8StringView String);
template<> UE_API TOptional<int32>				Parse(FUtf8StringView String);
template<> UE_API TOptional<int64>				Parse(FUtf8StringView String);
template<> UE_API TOptional<uint8> 				Parse(FUtf8StringView String);
template<> UE_API TOptional<uint16>				Parse(FUtf8StringView String);
template<> UE_API TOptional<uint32>				Parse(FUtf8StringView String);
template<> UE_API TOptional<uint64>				Parse(FUtf8StringView String);
template<> UE_API TOptional<float>				Parse(FUtf8StringView String);
template<> UE_API TOptional<double>				Parse(FUtf8StringView String);
template<> UE_API TOptional<char>				Parse(FUtf8StringView String);
template<> UE_API TOptional<char8_t>			Parse(FUtf8StringView String);
template<> UE_API TOptional<char16_t>			Parse(FUtf8StringView String);
template<> UE_API TOptional<char32_t>			Parse(FUtf8StringView String);

template<typename T> TOptional<T> ParseHex(FUtf8StringView String)
{
	static_assert(!sizeof(T), "Unsupported type for ParseHex");
}
template<> UE_API TOptional<uint8>				ParseHex(FUtf8StringView String);
template<> UE_API TOptional<uint16>				ParseHex(FUtf8StringView String);
template<> UE_API TOptional<uint32>				ParseHex(FUtf8StringView String);
template<> UE_API TOptional<uint64>				ParseHex(FUtf8StringView String);

///////////////////////////////////////////////////////////////////////////////

void UE_API ParseYamlBatch(TArray64<uint8>& OutBinary, FUtf8StringView Yaml);
void UE_API ParseJsonBatch(TArray64<uint8>& OutBinary, FUtf8StringView Json);

} // namespace UE::Ness

#undef UE_API
