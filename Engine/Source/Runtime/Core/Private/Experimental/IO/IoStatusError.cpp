// Copyright Epic Games, Inc. All Rights Reserved.

#include "Experimental/IO/IoStatusError.h"
#include "IO/IoStatus.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/Text.h"


namespace UE::UnifiedError::IoStore
{
	class FIoStoreErrorDetails : public UE::UnifiedError::FRefCountedErrorDetails
	{
	private:
		FString ErrorMessage;
		mutable FUtf8String CachedErrorName;
		static const FText GenericErrorFormatString;
	public:
		FIoStoreErrorDetails(const FStringView& InErrorMessage)
		{
			ErrorMessage = InErrorMessage;
		}

		const FUtf8String& GetErrorName(const FError& Error) const
		{
			if (CachedErrorName.IsEmpty() && (ErrorMessage[0] != TEXT('\0')))
			{
				CachedErrorName = TCHAR_TO_UTF8(GetIoErrorText(EIoErrorCode(Error.GetErrorCode())));
			}
			return CachedErrorName;
		}

		/*

		virtual UE::UnifiedError::FAnyString GetErrorCodeString(const FError& Error) const final
		{
			UE::UnifiedError::FAnyString Result; 
			Result.CopyString(TCHAR_TO_UTF8(GetIoErrorText(EIoErrorCode(Error.GetErrorCode()))));
			return Result;
		}

		virtual UE::UnifiedError::FAnyString GetModuleIdString(const FError& Error) const final
		{
			UE::UnifiedError::FAnyString Result;
			Result.ReferenceString(UE::UnifiedError::IoStore::StaticModuleName);
			return Result;

		}
*/

		virtual const FText GetErrorFormatString(const FError& Error) const final override
		{
			return GenericErrorFormatString;
		}

		virtual void SerializeToCb(FCbWriter& Writer, const FError& Error) const override
		{
			Writer.BeginObject();
			if (Error.GetModuleId() == UE::UnifiedError::IoStore::StaticModuleId)
			{
				Writer.AddString(UTF8TEXTVIEW("ErrorCodeString"), GetIoErrorText(EIoErrorCode(Error.GetErrorCode())));
				Writer.AddString(UTF8TEXTVIEW("ModuleIdString"), UE::UnifiedError::IoStore::StaticModuleName);
				Writer.AddInteger(UTF8TEXTVIEW("ErrorCode"), Error.GetErrorCode());
				Writer.AddInteger(UTF8TEXTVIEW("ModuleId"), Error.GetModuleId());
			}
			Writer.AddString(UTF8TEXTVIEW("IoStoreErrorMessage"), ErrorMessage);
			Writer.AddString(UTF8TEXTVIEW("$format"), UTF8TEXTVIEW("{IoStoreErrorMessage}"));
			Writer.AddString(UTF8TEXTVIEW("$type"), UTF8TEXTVIEW("FIoStoreErrorDetails"));
			Writer.EndObject();
		}

		virtual void GetErrorProperties(const FError& Error, IErrorPropertyExtractor& OutProperties) const override
		{
			OutProperties.AddProperty(UTF8TEXTVIEW("ErrorCodeString"), GetErrorName(Error));
			OutProperties.AddProperty(UTF8TEXTVIEW("ModuleIdString"), UE::UnifiedError::IoStore::StaticModuleName);
			OutProperties.AddProperty(UTF8TEXTVIEW("ErrorCode"), Error.GetErrorCode());
			OutProperties.AddProperty(UTF8TEXTVIEW("ModuleId"), Error.GetModuleId());
			OutProperties.AddProperty(UTF8TEXTVIEW("IoStoreErrorMessage"), ErrorMessage);
		}

		virtual const FAnsiStringView GetErrorDetailsTypeName() const override
		{
			return ANSITEXTVIEW("FIoStoreErrorDetails");
		}
		virtual const FAnsiStringView GetErrorDetailsTypeNameForLog() const override 
		{
			return ANSITEXTVIEW("FIoStoreErrorDetails");
		}
	};

	const FText FIoStoreErrorDetails::GenericErrorFormatString = NSLOCTEXT("IoStore", "GenericErrorMessage", "{FIoStoreErrorDetails}");


	CORE_API UE::UnifiedError::FError ConvertError(const FIoStatus& Status)
	{
		TRefCountPtr<FIoStoreErrorDetails> ErrorDetails = new FIoStoreErrorDetails(Status.GetErrorMessage());
		return FError(UE::UnifiedError::IoStore::StaticModuleId, (int32)(Status.GetErrorCode()), ErrorDetails);
	}
}