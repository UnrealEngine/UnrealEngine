// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GrpcCore/GrpcHeaders.h"
#include "GrpcCore/GrpcCallOptions.h"
#include "GrpcCore/GrpcCoreModule.h"
#include "GrpcCore/GrpcMetadata.h"
#include "GrpcCore/GrpcStatus.h"

namespace UE::Grpc
{
	const TCHAR* const Header_Path          = TEXT(":path");
	const TCHAR* const Header_Method        = TEXT(":method");
	const TCHAR* const Header_Scheme        = TEXT(":scheme");
	const TCHAR* const Header_Authority     = TEXT(":authority");
	const TCHAR* const Header_ContentType   = TEXT("content-type");
	const TCHAR* const Header_TE            = TEXT("te");
	const TCHAR* const Header_Authorization = TEXT("authorization");
	const TCHAR* const Header_GrpcTimeout   = TEXT("grpc-timeout");
	const TCHAR* const Header_GrpcStatus    = TEXT("grpc-status");
	const TCHAR* const Header_GrpcMessage   = TEXT("grpc-message");
	const TCHAR* const ContentType_Grpc     = TEXT("application/grpc");

	namespace
	{
		// Request metadata keys the stack owns. Keys are lowercased by FGrpcMetadata::Add; compare without case
		// anyway, since Entries is public.
		bool IsReservedMetadataKey(const FString& Key, bool bHasAuthToken)
		{
			if (Key.StartsWith(TEXT(":")))
			{
				return true;
			}
			static const TCHAR* const ReservedKeys[] =
			{
				TEXT("content-type"),
				TEXT("te"),
				TEXT("grpc-timeout"),
				TEXT("grpc-status"),
				TEXT("grpc-message"),
				TEXT("grpc-encoding"),
				TEXT("grpc-accept-encoding"),
			};
			for (const TCHAR* Reserved : ReservedKeys)
			{
				if (Key.Equals(Reserved, ESearchCase::IgnoreCase))
				{
					return true;
				}
			}
			return bHasAuthToken && Key.Equals(Header_Authorization, ESearchCase::IgnoreCase);
		}
	}

	void BuildRequestHeaders(const FString& Authority, const FString& Path, const FGrpcCallOptions& Options, FGrpcMetadata& OutHeaders)
	{
		// Authority/Path are passed for completeness and future use; the transport injects the actual
		// pseudo-headers from its StartStream arguments. We still emit the application-level headers.
		(void)Authority;
		(void)Path;

		OutHeaders.Set(Header_ContentType, ContentType_Grpc);
		OutHeaders.Set(Header_TE, TEXT("trailers"));

		if (Options.Deadline.IsSet())
		{
			OutHeaders.Set(Header_GrpcTimeout, FGrpcCallOptions::FormatGrpcTimeout(Options.Deadline.GetValue()));
		}

		if (!Options.AuthToken.IsEmpty())
		{
			OutHeaders.Set(Header_Authorization, FString::Printf(TEXT("Bearer %s"), *Options.AuthToken));
		}

		// Append caller-supplied custom metadata last (Add preserves duplicates already present in
		// the caller's metadata). Keys the stack owns are dropped: pseudo-headers (':'), the headers set above,
		// the trailer and compression headers, and authorization when AuthToken supplies it.
		bool bWarned = false;
		for (const TPair<FString, FString>& Entry : Options.Metadata.Entries)
		{
			if (IsReservedMetadataKey(Entry.Key, !Options.AuthToken.IsEmpty()))
			{
				if (!bWarned)
				{
					bWarned = true;
					UE_LOGF(LogGrpcCore, Warning, "Dropped reserved request metadata key '%ls' (the gRPC stack sets it)", *Entry.Key);
				}
				continue;
			}
			OutHeaders.Add(Entry.Key, Entry.Value);
		}
	}

	FGrpcError ParseTrailers(const FGrpcMetadata& Trailers)
	{
		FGrpcError Error(EGrpcStatus::Unknown);

		if (const FString* StatusStr = Trailers.Find(Header_GrpcStatus))
		{
			// grpc-status is a plain non-negative decimal integer. Validate strictly (IsNumeric() would
			// accept "1.5"/"+5"); anything malformed maps to Unknown per spec.
			// Accumulate the value here, stopping once it leaves 0..16: FCString::Atoi truncates or saturates an
			// overflowing value per platform (through a 64-bit long, "4294967296" becomes 0, i.e. OK).
			bool bValid = !StatusStr->IsEmpty();
			int32 Value = 0;
			for (const TCHAR Ch : *StatusStr)
			{
				if (Ch < TEXT('0') || Ch > TEXT('9'))
				{
					bValid = false;
					break;
				}
				Value = Value * 10 + static_cast<int32>(Ch - TEXT('0'));
				if (Value > static_cast<int32>(EGrpcStatus::Unauthenticated))
				{
					bValid = false;
					break;
				}
			}
			Error.Status = bValid ? GrpcStatusFromInt(Value) : EGrpcStatus::Unknown;
		}

		if (const FString* MessageStr = Trailers.Find(Header_GrpcMessage))
		{
			Error.Message = PercentDecodeGrpcMessage(*MessageStr);
		}

		return Error;
	}

	FString PercentEncodeGrpcMessage(const FString& In)
	{
		// Operate on UTF-8 bytes; escape anything outside printable ASCII or the percent sign.
		FTCHARToUTF8 Utf8(*In);
		const uint8* Bytes = reinterpret_cast<const uint8*>(Utf8.Get());
		const int32 NumBytes = Utf8.Length();

		FString Out;
		Out.Reserve(NumBytes);

		static const TCHAR HexDigits[] = TEXT("0123456789ABCDEF");
		for (int32 Index = 0; Index < NumBytes; ++Index)
		{
			const uint8 Byte = Bytes[Index];
			if (Byte >= 0x20 && Byte <= 0x7E && Byte != static_cast<uint8>('%'))
			{
				Out.AppendChar(static_cast<TCHAR>(Byte));
			}
			else
			{
				Out.AppendChar(TEXT('%'));
				Out.AppendChar(HexDigits[(Byte >> 4) & 0xF]);
				Out.AppendChar(HexDigits[Byte & 0xF]);
			}
		}

		return Out;
	}

	FString PercentDecodeGrpcMessage(const FString& In)
	{
		auto HexValue = [](TCHAR Ch, uint8& OutValue) -> bool
		{
			if (Ch >= TEXT('0') && Ch <= TEXT('9')) { OutValue = static_cast<uint8>(Ch - TEXT('0')); return true; }
			if (Ch >= TEXT('A') && Ch <= TEXT('F')) { OutValue = static_cast<uint8>(Ch - TEXT('A') + 10); return true; }
			if (Ch >= TEXT('a') && Ch <= TEXT('f')) { OutValue = static_cast<uint8>(Ch - TEXT('a') + 10); return true; }
			return false;
		};

		// Decode to a byte buffer, then interpret the bytes as UTF-8.
		TArray<uint8> DecodedBytes;
		DecodedBytes.Reserve(In.Len());

		const int32 Len = In.Len();
		for (int32 Index = 0; Index < Len; ++Index)
		{
			const TCHAR Ch = In[Index];
			uint8 High, Low;
			if (Ch == TEXT('%') && Index + 2 < Len && HexValue(In[Index + 1], High) && HexValue(In[Index + 2], Low))
			{
				DecodedBytes.Add(static_cast<uint8>((High << 4) | Low));
				Index += 2;
			}
			else
			{
				// Pass through (including malformed escapes). Encode this single char as UTF-8.
				const FString Single = FString::ConstructFromPtrSize(&Ch, 1);
				FTCHARToUTF8 Utf8(*Single);
				DecodedBytes.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
			}
		}

		FUTF8ToTCHAR Converted(reinterpret_cast<const ANSICHAR*>(DecodedBytes.GetData()), DecodedBytes.Num());
		return FString::ConstructFromPtrSize(Converted.Get(), Converted.Length());
	}
}
