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
		FIoStatus::FErrorMessage ErrorMessage;
		mutable FUtf8String CachedErrorName;
		static const FText GenericErrorFormatString;
	public:
		FIoStoreErrorDetails(const FIoStatus::FErrorMessage& InErrorMessage)
		{
			FCString::Strncpy(ErrorMessage, InErrorMessage, FIoStatus::MaxErrorMessageLength);
		}

		virtual const FUtf8String& GetErrorName(const FError& Error) const final
		{
			if (CachedErrorName.IsEmpty() && (ErrorMessage[0] != TEXT('\0')))
			{
				CachedErrorName = TCHAR_TO_UTF8(GetIoErrorText(EIoErrorCode(Error.GetErrorCode())));
			}
			return CachedErrorName;
		}
		virtual const FText& GetErrorFormatString(const FError& Error) const final
		{
			return GenericErrorFormatString;
		}

		virtual void GetErrorProperties(const FError& Error, IErrorPropertyExtractor& OutProperties) const override
		{
			OutProperties.AddProperty(UTF8TEXTVIEW("IoStoreErrorMessage"), FStringView(ErrorMessage));
		}

	};

	const FText FIoStoreErrorDetails::GenericErrorFormatString = NSLOCTEXT("IoStore", "GenericErrorMessage", "{IoStoreErrorMessage}");

	// allow access to the private FError implementation
	class FIoStoreError : public FError
	{
	public:

		FIoStoreError(const EIoErrorCode InErrorCode, const IErrorDetails* ErrorDetails) : FError(UE::UnifiedError::IoStore::StaticModuleId, (int32)(InErrorCode), ErrorDetails)
		{
		}
	};

	CORE_API UE::UnifiedError::FError ConvertError(const FIoStatus& Status)
	{
		FIoStoreErrorDetails* ErrorDetails = new FIoStoreErrorDetails(Status.GetErrorMessage());
		return FIoStoreError(Status.GetErrorCode(), ErrorDetails);
	}
}